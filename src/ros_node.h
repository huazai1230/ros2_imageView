#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <QVector>

#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <rclcpp/rclcpp.hpp>
#include <rclcpp/executors/single_threaded_executor.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>
#include <sensor_msgs/msg/image.hpp>

// 一路可订阅的图像话题：把 X 与 X/compressed 合并成一个条目。
// rawName / compressedName 记录实际存在发布者的话题名，订阅时不做任何名字猜测。
struct ImageTopic
{
    QString name;              // 显示用的基础话题名（不带 /compressed 后缀）
    QString rawName;           // 实际的 sensor_msgs/msg/Image 话题名
    QString compressedName;    // 实际的 sensor_msgs/msg/CompressedImage 话题名
    bool hasRaw = false;
    bool hasCompressed = false;
};

// ROS 2 侧封装：话题发现、按格订阅、图像解码。
// 订阅回调运行在独立 spin 线程，只缓存消息指针，不做解码；
// 解码与绘制全部在 UI 线程通过 takeFrame() 完成，避免阻塞 spin。
class RosNode : public QObject
{
    Q_OBJECT

public:
    explicit RosNode(int paneCount, QObject * parent = nullptr);
    ~RosNode() override;

    void start();
    void stop();

    // 扫描当前可用图像话题（UI 线程调用）
    QVector<ImageTopic> discoverTopics();

    // 让第 pane 格订阅指定话题（compressed 优先；空话题表示取消订阅）。
    // 返回 false 表示没有建立订阅：话题为空，或类型未知（等待下一次扫描再说）。
    bool subscribePane(int pane, const ImageTopic & topic);

    // 取最新帧：有新帧才返回 true，image 为解码结果，stampSec 为图像时间戳
    bool takeFrame(int pane, QImage & image, double & stampSec);

private:
    struct Slot
    {
        std::mutex mutex;
        std::shared_ptr<const sensor_msgs::msg::CompressedImage> compressed;
        std::shared_ptr<const sensor_msgs::msg::Image> raw;
        double stamp = 0.0;
        bool fresh = false;
        rclcpp::SubscriptionBase::SharedPtr subscription;
    };

    void onCompressed(int pane, const sensor_msgs::msg::CompressedImage & msg);
    void onRaw(int pane, const sensor_msgs::msg::Image & msg);

    rclcpp::Node::SharedPtr node_;
    rclcpp::executors::SingleThreadedExecutor::SharedPtr executor_;
    std::thread spinThread_;
    bool running_ = false;
    std::vector<std::unique_ptr<Slot>> slots_;
};
