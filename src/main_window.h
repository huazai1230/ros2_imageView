#pragma once

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

#include "layout.h"
#include "ros_node.h"

class QLabel;
class QSplitter;
class QTimer;
class QToolButton;
class ImagePane;
class VideoRecorder;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget * parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent * event) override;

private:
    struct AppliedTopic
    {
        QString name;
        bool compressed = false;
    };

    void buildUi();
    void loadSettings();
    void saveSettings();

    ImagePane * paneFor(int index);
    void applyLayout(const QString & id, bool restoreState);
    void showLayoutMenu();
    void chooseCustomGrid();
    void updateLayoutButton();

    void scanTopics();
    void applyTopic(int pane, const QString & topic, bool force);
    void updateFrameInterval();

    void startRecording(int pane);
    void stopRecording(int pane);
    void stopAllRecordings();
    void chooseRecordDir();

    void toggleMaximize(int pane);
    void enterMaximize(int pane);
    void exitMaximize();

    void pollFrames();
    void updateStatusBar();

    RosNode * ros_ = nullptr;
    QVector<ImagePane *> panes_;              // 格子池，按序号复用
    QVector<VideoRecorder *> recorders_;
    QVector<QString> paneTopics_;             // 各格子记住的话题
    QVector<AppliedTopic> applied_;

    QWidget * paneStash_ = nullptr;           // 未进入布局的格子挂载点（隐藏）
    QWidget * layoutHost_ = nullptr;          // 当前布局树容器
    QWidget * maxHost_ = nullptr;             // 最大化容器
    QWidget * layoutRoot_ = nullptr;          // 布局树根，可能是格子或 splitter

    QSplitter * maxParent_ = nullptr;
    QList<int> maxSizes_;
    int maxIndex_ = -1;
    int maximizedPane_ = -1;

    QToolButton * layoutBtn_ = nullptr;
    QTimer * frameTimer_ = nullptr;
    QTimer * scanTimer_ = nullptr;
    QLabel * statusLabel_ = nullptr;

    QHash<QString, ImageTopic> topicIndex_;
    QStringList knownTopics_;
    QString layoutId_;
    QString recordDir_;
    int paneCount_ = 0;
    bool topicsInitialized_ = false;
};
