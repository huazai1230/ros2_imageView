#include "video_recorder.h"

#include <QDir>
#include <QFileInfo>

#include <opencv2/videoio.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
constexpr int kMaxQueuedFrames = 60;  // 编码跟不上时主动丢帧，避免内存膨胀

cv::Mat toBgrMat(const QImage & image)
{
    const QImage bgr = image.convertToFormat(QImage::Format_BGR888);
    cv::Mat mat(bgr.height(), bgr.width(), CV_8UC3);
    for (int y = 0; y < bgr.height(); ++y) {
        std::memcpy(mat.ptr(y), bgr.constScanLine(y), static_cast<size_t>(bgr.width()) * 3);
    }
    return mat;
}
}  // namespace

VideoRecorder::VideoRecorder(const QString & filePath, int fps, QObject * parent)
    : QThread(parent)
    , filePath_(filePath)
    , fps_(std::max(1, fps))
{
}

VideoRecorder::~VideoRecorder()
{
    {
        QMutexLocker locker(&mutex_);
        running_ = false;
    }
    cond_.wakeAll();
    if (isRunning()) {
        wait();
    }
}

void VideoRecorder::push(const QImage & image, double stampSec)
{
    if (image.isNull()) {
        return;
    }
    QMutexLocker locker(&mutex_);
    if (!running_) {
        return;
    }
    if (queue_.size() >= kMaxQueuedFrames) {
        return;  // 编码落后时丢弃最新帧
    }
    queue_.enqueue(qMakePair(image, stampSec));
    cond_.wakeOne();
}

void VideoRecorder::requestStop()
{
    {
        QMutexLocker locker(&mutex_);
        if (!running_) {
            if (isRunning()) {
                wait();
            }
            return;
        }
        running_ = false;
    }
    cond_.wakeAll();
    if (isRunning()) {
        wait();
    }
    emit recordingFinished(filePath_, written_);
}

QString VideoRecorder::lastError() const
{
    QMutexLocker locker(&mutex_);
    return error_;
}

void VideoRecorder::run()
{
    QDir().mkpath(QFileInfo(filePath_).absolutePath());

    cv::VideoWriter writer;
    QSize outputSize;
    double lastStamp = -1.0;
    qint64 written = 0;

    for (;;) {
        QImage image;
        double stamp = 0.0;
        {
            QMutexLocker locker(&mutex_);
            while (running_ && queue_.isEmpty()) {
                cond_.wait(&mutex_, 200);
            }
            if (queue_.isEmpty()) {
                if (!running_) {
                    break;
                }
                continue;
            }
            const QPair<QImage, double> item = queue_.dequeue();
            image = item.first;
            stamp = item.second;
        }
        if (image.isNull()) {
            continue;
        }

        if (!writer.isOpened()) {
            outputSize = image.size();
            writer.open(filePath_.toStdString(), cv::VideoWriter::fourcc('m', 'p', '4', 'v'),
                        fps_, cv::Size(outputSize.width(), outputSize.height()));
            if (!writer.isOpened()) {
                QMutexLocker locker(&mutex_);
                error_ = QStringLiteral("Cannot create video file: %1 (mp4v encoder missing?)")
                             .arg(filePath_);
                running_ = false;
                break;
            }
        }

        if (image.size() != outputSize) {
            image = image.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }

        // 按时间戳间隔补帧，保证视频时长与真实时间一致
        int repeat = 1;
        if (lastStamp >= 0.0 && stamp > lastStamp) {
            repeat = static_cast<int>(std::lround((stamp - lastStamp) * fps_));
            repeat = std::clamp(repeat, 1, fps_ * 5);
        }
        const cv::Mat frame = toBgrMat(image);
        for (int i = 0; i < repeat; ++i) {
            writer.write(frame);
            ++written;
        }
        lastStamp = stamp;

        QMutexLocker locker(&mutex_);
        written_ = written;
    }

    if (writer.isOpened()) {
        writer.release();
    }
    QMutexLocker locker(&mutex_);
    written_ = written;
    running_ = false;
}
