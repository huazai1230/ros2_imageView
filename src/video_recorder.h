#pragma once

#include <QImage>
#include <QMutex>
#include <QPair>
#include <QQueue>
#include <QString>
#include <QThread>
#include <QWaitCondition>

// MP4 录制线程：UI 线程只入队，编码在本线程完成。
// 按帧时间戳重复写入上一帧，保证视频时长与真实时间一致。
class VideoRecorder : public QThread
{
    Q_OBJECT

public:
    explicit VideoRecorder(const QString & filePath, int fps = 25, QObject * parent = nullptr);
    ~VideoRecorder() override;

    // 投递一帧（UI 线程调用）
    void push(const QImage & image, double stampSec);

    // 请求停止：停止入队、排空队列、释放文件并等待线程结束
    void requestStop();

    QString filePath() const { return filePath_; }
    qint64 frameCount() const { return written_; }
    QString lastError() const;

signals:
    void recordingFinished(const QString & filePath, qint64 frames);

protected:
    void run() override;

private:
    mutable QMutex mutex_;
    QWaitCondition cond_;
    QQueue<QPair<QImage, double>> queue_;
    bool running_ = true;
    bool started_ = false;

    QString filePath_;
    int fps_ = 25;
    qint64 written_ = 0;
    QString error_;
};
