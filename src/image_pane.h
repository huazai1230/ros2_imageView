#pragma once

#include <QElapsedTimer>
#include <QFrame>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

class QComboBox;
class QLabel;
class QToolButton;

// 自绘图像画布：黑底、等比缩放、无平滑（低开销）
class ImageCanvas : public QWidget
{
    Q_OBJECT

public:
    explicit ImageCanvas(QWidget * parent = nullptr);

    void setImage(const QImage & image);
    void clear();
    QSize minimumSizeHint() const override;

signals:
    void doubleClicked();

protected:
    void paintEvent(QPaintEvent * event) override;
    void mouseDoubleClickEvent(QMouseEvent * event) override;

private:
    QImage image_;
};

// 单个图像小窗格：话题选择 + 刷新 + 录制 + 画面
class ImagePane : public QFrame
{
    Q_OBJECT

public:
    explicit ImagePane(int index, QWidget * parent = nullptr);

    int index() const { return index_; }
    QString currentTopic() const;
    bool isRecording() const { return recording_; }

    // 重建话题下拉框（保持 current 选中；若 current 不在列表中也保留为“无发布”项）
    void setTopics(const QStringList & topics, const QString & current);
    void setImage(const QImage & image);
    // 切换订阅后清空画面：回到等待状态，录制按钮随之置灰
    void resetFrame();
    void setRecording(bool on, const QString & filePath = QString());
    int framesShown() const { return totalFrames_; }

signals:
    void topicActivated(int pane, const QString & topic);
    void refreshRequested(int pane);
    void recordToggled(int pane, bool on);
    void maximizeToggled(int pane);  // 双击画面：最大化 / 还原

private:
    void applyFrameStyle();
    void updateStatus();
    void updateRecordButton();

    int index_ = 0;
    QComboBox * combo_ = nullptr;
    QToolButton * refreshBtn_ = nullptr;
    QToolButton * recordBtn_ = nullptr;
    QLabel * statusLabel_ = nullptr;
    ImageCanvas * canvas_ = nullptr;

    QElapsedTimer fpsTimer_;
    int frameCount_ = 0;
    int totalFrames_ = 0;
    double fps_ = 0.0;
    QSize imageSize_;
    bool recording_ = false;
    bool hasImage_ = false;  // 当前是否已有画面（无画面时不允许开始录制）
};
