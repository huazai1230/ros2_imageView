#include "ros_node.h"

#include <QMap>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace
{
double stampToSec(const builtin_interfaces::msg::Time & stamp)
{
    return static_cast<double>(stamp.sec) + static_cast<double>(stamp.nanosec) * 1e-9;
}

// 把 sensor_msgs/Image 转成 QImage（深拷贝，避免引用 ROS 消息内存）
QImage decodeRawImage(const sensor_msgs::msg::Image & msg)
{
    const int w = static_cast<int>(msg.width);
    const int h = static_cast<int>(msg.height);
    const int step = static_cast<int>(msg.step);
    if (w <= 0 || h <= 0 || msg.data.empty() || step <= 0) {
        return QImage();
    }

    const QString encoding = QString::fromStdString(msg.encoding);
    const uchar * bits = msg.data.data();

    if (encoding == QLatin1String("rgb8")) {
        return QImage(bits, w, h, step, QImage::Format_RGB888).copy();
    }
    if (encoding == QLatin1String("bgr8")) {
        return QImage(bits, w, h, step, QImage::Format_RGB888).copy().rgbSwapped();
    }
    if (encoding == QLatin1String("rgba8")) {
        return QImage(bits, w, h, step, QImage::Format_RGBA8888).copy();
    }
    if (encoding == QLatin1String("bgra8")) {
        // 小端平台上内存序 B,G,R,A 与 ARGB32 一致
        return QImage(bits, w, h, step, QImage::Format_ARGB32).copy();
    }
    if (encoding == QLatin1String("mono8")) {
        return QImage(bits, w, h, step, QImage::Format_Grayscale8).copy();
    }
    if (encoding == QLatin1String("mono16")) {
        QImage img(w, h, QImage::Format_Grayscale8);
        for (int y = 0; y < h; ++y) {
            const auto * src =
                reinterpret_cast<const uint16_t *>(bits + static_cast<size_t>(y) * step);
            uchar * dst = img.scanLine(y);
            for (int x = 0; x < w; ++x) {
                dst[x] = static_cast<uchar>(src[x] >> 8);
            }
        }
        return img;
    }
    return QImage();
}
}  // namespace

RosNode::RosNode(int paneCount, QObject * parent)
    : QObject(parent)
{
    node_ = rclcpp::Node::make_shared("ros2_image_view");
    executor_ = std::make_shared<rclcpp::executors::SingleThreadedExecutor>();
    executor_->add_node(node_);

    slots_.reserve(static_cast<size_t>(std::max(paneCount, 1)));
    for (int i = 0; i < paneCount; ++i) {
        slots_.push_back(std::make_unique<Slot>());
    }
}

RosNode::~RosNode()
{
    stop();
}

void RosNode::start()
{
    if (running_) {
        return;
    }
    running_ = true;
    spinThread_ = std::thread([this]() { executor_->spin(); });
}

void RosNode::stop()
{
    if (running_) {
        running_ = false;
        executor_->cancel();
    }
    if (spinThread_.joinable()) {
        spinThread_.join();
    }
}

QVector<ImageTopic> RosNode::discoverTopics()
{
    QVector<ImageTopic> result;
    if (!rclcpp::ok()) {
        return result;  // 已 shutdown（例如终端 Ctrl+C），不再访问图接口
    }

    QMap<QString, ImageTopic> merged;
    try {
        const auto topics = node_->get_topic_names_and_types();
        for (const auto & entry : topics) {
            const QString fullName = QString::fromStdString(entry.first);
            bool raw = false;
            bool compressed = false;
            for (const auto & type : entry.second) {
                if (type == "sensor_msgs/msg/Image") {
                    raw = true;
                } else if (type == "sensor_msgs/msg/CompressedImage") {
                    compressed = true;
                }
            }
            if (!raw && !compressed) {
                continue;
            }
            // 只统计确实有发布者的话题。图中同时会出现“只有订阅者”的话题条目，
            // 例如本程序自己的订阅；把它当成发布能力会导出自证式的错误订阅。
            if (node_->get_publishers_info_by_topic(entry.first).empty()) {
                continue;
            }

            QString base = fullName;
            if (compressed && !raw && base.endsWith(QLatin1String("/compressed"))) {
                base.chop(static_cast<int>(QStringLiteral("/compressed").size()));
            }
            if (base.isEmpty()) {
                continue;
            }

            ImageTopic & item = merged[base];
            item.name = base;
            if (raw) {
                item.hasRaw = true;
                item.rawName = fullName;
            }
            if (compressed) {
                item.hasCompressed = true;
                item.compressedName = fullName;
            }
        }
    } catch (const std::exception &) {
        return result;  // 上下文失效时安静失败，下一次扫描再试
    }

    result.reserve(merged.size());
    for (auto it = merged.constBegin(); it != merged.constEnd(); ++it) {
        result.push_back(it.value());
    }
    return result;
}

bool RosNode::subscribePane(int pane, const ImageTopic & topic)
{
    if (pane < 0 || pane >= static_cast<int>(slots_.size())) {
        return false;
    }
    auto & slot = *slots_[static_cast<size_t>(pane)];

    rclcpp::SubscriptionBase::SharedPtr previous;
    {
        std::lock_guard<std::mutex> lock(slot.mutex);
        previous = std::move(slot.subscription);
        slot.compressed.reset();
        slot.raw.reset();
        slot.stamp = 0.0;
        slot.fresh = false;
    }
    previous.reset();

    if (topic.name.isEmpty()) {
        return false;
    }

    // 只订阅确实存在的发布话题，名字与类型都不猜。
    std::string name;
    bool useCompressed = false;
    if (topic.hasCompressed && !topic.compressedName.isEmpty()) {
        name = topic.compressedName.toStdString();
        useCompressed = true;
    } else if (topic.hasRaw && !topic.rawName.isEmpty()) {
        name = topic.rawName.toStdString();
        useCompressed = false;
    } else {
        return false;  // 类型未知（例如话题刚出现还没被扫描到），等下一次扫描重试
    }

    rclcpp::SubscriptionBase::SharedPtr subscription;
    try {
        if (useCompressed) {
            subscription = node_->create_subscription<sensor_msgs::msg::CompressedImage>(
                name, rclcpp::SensorDataQoS(),
                [this, pane](const sensor_msgs::msg::CompressedImage & msg) {
                    onCompressed(pane, msg);
                });
        } else {
            subscription = node_->create_subscription<sensor_msgs::msg::Image>(
                name, rclcpp::SensorDataQoS(),
                [this, pane](const sensor_msgs::msg::Image & msg) { onRaw(pane, msg); });
        }
    } catch (const std::exception &) {
        return false;  // 上下文已失效
    }

    std::lock_guard<std::mutex> lock(slot.mutex);
    slot.subscription = subscription;
    return true;
}

void RosNode::onCompressed(int pane, const sensor_msgs::msg::CompressedImage & msg)
{
    if (pane < 0 || pane >= static_cast<int>(slots_.size())) {
        return;
    }
    // spin 线程只做拷贝，不解码
    auto copy = std::make_shared<sensor_msgs::msg::CompressedImage>(msg);
    double stamp = stampToSec(copy->header.stamp);
    if (stamp <= 0.0) {
        stamp = node_->now().seconds();
    }

    auto & slot = *slots_[static_cast<size_t>(pane)];
    std::lock_guard<std::mutex> lock(slot.mutex);
    slot.compressed = std::move(copy);
    slot.raw.reset();
    slot.stamp = stamp;
    slot.fresh = true;
}

void RosNode::onRaw(int pane, const sensor_msgs::msg::Image & msg)
{
    if (pane < 0 || pane >= static_cast<int>(slots_.size())) {
        return;
    }
    auto copy = std::make_shared<sensor_msgs::msg::Image>(msg);
    double stamp = stampToSec(copy->header.stamp);
    if (stamp <= 0.0) {
        stamp = node_->now().seconds();
    }

    auto & slot = *slots_[static_cast<size_t>(pane)];
    std::lock_guard<std::mutex> lock(slot.mutex);
    slot.raw = std::move(copy);
    slot.compressed.reset();
    slot.stamp = stamp;
    slot.fresh = true;
}

bool RosNode::takeFrame(int pane, QImage & image, double & stampSec)
{
    if (pane < 0 || pane >= static_cast<int>(slots_.size())) {
        return false;
    }
    auto & slot = *slots_[static_cast<size_t>(pane)];

    std::shared_ptr<const sensor_msgs::msg::CompressedImage> compressed;
    std::shared_ptr<const sensor_msgs::msg::Image> raw;
    double stamp = 0.0;
    {
        std::lock_guard<std::mutex> lock(slot.mutex);
        if (!slot.fresh) {
            return false;
        }
        slot.fresh = false;
        compressed = slot.compressed;
        raw = slot.raw;
        stamp = slot.stamp;
    }

    QImage decoded;
    if (compressed && !compressed->data.empty()) {
        const QByteArray bytes(reinterpret_cast<const char *>(compressed->data.data()),
                               static_cast<int>(compressed->data.size()));
        decoded = QImage::fromData(bytes);
    } else if (raw) {
        decoded = decodeRawImage(*raw);
    }
    if (decoded.isNull()) {
        return false;
    }

    image = decoded;
    stampSec = stamp;
    return true;
}
