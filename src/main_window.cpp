#include "main_window.h"

#include "image_pane.h"
#include "video_recorder.h"

#include <QCloseEvent>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{
constexpr int kFramePollMs = 30;    // 少量格子时的刷取周期（约 33Hz）
constexpr int kTopicScanMs = 2000;  // 话题自动探测周期
constexpr int kRecordFps = 25;      // 录制帧率

// 格子越多，UI 线程逐格解码的压力越大，按格数放宽轮询间隔
int pollIntervalForPanes(int panes)
{
    if (panes > 9) {
        return 70;
    }
    if (panes > 6) {
        return 50;
    }
    if (panes > 4) {
        return 40;
    }
    return kFramePollMs;
}

QString defaultRecordDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (base.isEmpty()) {
        base = QDir::homePath();
    }
    return QDir(base).filePath(QStringLiteral("ros2_imageView"));
}
}  // namespace

MainWindow::MainWindow(QWidget * parent)
    : QMainWindow(parent)
{
    ros_ = new RosNode(Layouts::kMaxPanes, this);
    recordDir_ = defaultRecordDir();

    panes_ = QVector<ImagePane *>(Layouts::kMaxPanes, nullptr);
    recorders_ = QVector<VideoRecorder *>(Layouts::kMaxPanes, nullptr);
    paneTopics_ = QVector<QString>(Layouts::kMaxPanes, QString());
    applied_.resize(Layouts::kMaxPanes);

    buildUi();

    frameTimer_ = new QTimer(this);
    frameTimer_->setInterval(kFramePollMs);
    connect(frameTimer_, &QTimer::timeout, this, &MainWindow::pollFrames);
    frameTimer_->start();

    scanTimer_ = new QTimer(this);
    scanTimer_->setInterval(kTopicScanMs);
    connect(scanTimer_, &QTimer::timeout, this, &MainWindow::scanTopics);
    scanTimer_->start();

    loadSettings();

    ros_->start();
    scanTopics();
    applyLayout(layoutId_, true);

    updateStatusBar();
}

MainWindow::~MainWindow()
{
    stopAllRecordings();
    ros_->stop();
}

void MainWindow::buildUi()
{
    setWindowTitle(QStringLiteral("ROS2 IMAGE VIEW"));
    resize(1280, 800);

    auto * central = new QWidget(this);
    auto * root = new QVBoxLayout(central);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(4);

    auto * toolbar = new QHBoxLayout();
    toolbar->setSpacing(6);

    layoutBtn_ = new QToolButton(central);
    layoutBtn_->setText(QStringLiteral("Layout"));
    layoutBtn_->setToolTip(QStringLiteral("Choose pane layout: equal grid or main + side"));

    auto * rescanBtn = new QToolButton(central);
    rescanBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    rescanBtn->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    rescanBtn->setToolTip(QStringLiteral("Rescan image topics and resubscribe all panes"));

    auto * dirBtn = new QToolButton(central);
    dirBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    dirBtn->setIcon(style()->standardIcon(QStyle::SP_DirOpenIcon));
    dirBtn->setToolTip(QStringLiteral("Choose MP4 output folder"));

    auto * stopAllBtn = new QToolButton(central);
    stopAllBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    stopAllBtn->setIcon(style()->standardIcon(QStyle::SP_MediaStop));
    stopAllBtn->setToolTip(QStringLiteral("Stop all recordings"));

    toolbar->addWidget(layoutBtn_);
    toolbar->addWidget(rescanBtn);
    toolbar->addWidget(dirBtn);
    toolbar->addWidget(stopAllBtn);
    toolbar->addStretch(1);

    statusLabel_ = new QLabel(central);
    statusLabel_->setStyleSheet(QStringLiteral("color: #8b949e;"));
    toolbar->addWidget(statusLabel_);

    root->addLayout(toolbar);

    // 未进入布局的格子挂在这里，切布局时复用而不销毁
    paneStash_ = new QWidget(central);
    paneStash_->hide();

    layoutHost_ = new QWidget(central);
    auto * hostLayout = new QVBoxLayout(layoutHost_);
    hostLayout->setContentsMargins(0, 0, 0, 0);
    hostLayout->setSpacing(0);
    root->addWidget(layoutHost_, 1);

    maxHost_ = new QWidget(central);
    auto * maxLayout = new QVBoxLayout(maxHost_);
    maxLayout->setContentsMargins(0, 0, 0, 0);
    maxLayout->setSpacing(0);
    maxHost_->hide();
    root->addWidget(maxHost_, 1);

    setCentralWidget(central);

    connect(layoutBtn_, &QToolButton::clicked, this, &MainWindow::showLayoutMenu);
    connect(rescanBtn, &QToolButton::clicked, this, [this]() {
        scanTopics();
        for (int i = 0; i < paneCount_; ++i) {
            if (!paneTopics_[i].isEmpty()) {
                applyTopic(i, paneTopics_[i], true);
            }
        }
    });
    connect(dirBtn, &QToolButton::clicked, this, &MainWindow::chooseRecordDir);
    connect(stopAllBtn, &QToolButton::clicked, this, &MainWindow::stopAllRecordings);
}

void MainWindow::loadSettings()
{
    QSettings settings(QStringLiteral("rov"), QStringLiteral("ros2_imageView"));

    const QByteArray geometry = settings.value(QStringLiteral("ui/geometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }

    const QString savedDir = settings.value(QStringLiteral("record/dir")).toString();
    if (!savedDir.isEmpty()) {
        recordDir_ = savedDir;
    }

    layoutId_ = settings.value(QStringLiteral("layout/id"), QStringLiteral("grid_2x2")).toString();

    for (int i = 0; i < Layouts::kMaxPanes; ++i) {
        paneTopics_[i] = settings.value(QStringLiteral("pane/%1/topic").arg(i)).toString();
    }
}

void MainWindow::saveSettings()
{
    QSettings settings(QStringLiteral("rov"), QStringLiteral("ros2_imageView"));
    settings.setValue(QStringLiteral("ui/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("layout/id"), layoutId_);
    if (layoutRoot_ && !layoutId_.isEmpty()) {
        settings.setValue(QStringLiteral("layout/state/%1").arg(layoutId_),
                          Layouts::saveStates(layoutRoot_));
    }
    settings.setValue(QStringLiteral("record/dir"), recordDir_);
    for (int i = 0; i < Layouts::kMaxPanes; ++i) {
        settings.setValue(QStringLiteral("pane/%1/topic").arg(i), paneTopics_[i]);
    }
}

ImagePane * MainWindow::paneFor(int index)
{
    if (index < 0 || index >= Layouts::kMaxPanes) {
        return nullptr;
    }
    if (panes_[index]) {
        return panes_[index];
    }

    auto * pane = new ImagePane(index, paneStash_);
    panes_[index] = pane;

    connect(pane, &ImagePane::topicActivated, this,
            [this](int paneIndex, const QString & topic) {
                paneTopics_[paneIndex] = topic;
                applyTopic(paneIndex, topic, true);
            });
    connect(pane, &ImagePane::refreshRequested, this, [this](int paneIndex) {
        scanTopics();
        applyTopic(paneIndex, paneTopics_[paneIndex], true);
    });
    connect(pane, &ImagePane::recordToggled, this, [this](int paneIndex, bool on) {
        if (on) {
            startRecording(paneIndex);
        } else {
            stopRecording(paneIndex);
        }
    });
    connect(pane, &ImagePane::maximizeToggled, this, &MainWindow::toggleMaximize);

    return pane;
}

void MainWindow::applyLayout(const QString & id, bool restoreState)
{
    const LayoutSpec spec = Layouts::byId(id);
    if (layoutRoot_ && spec.id == layoutId_) {
        return;  // 布局未变，保留当前分隔条比例
    }

    if (maximizedPane_ >= 0) {
        exitMaximize();
    }
    stopAllRecordings();

    QSettings settings(QStringLiteral("rov"), QStringLiteral("ros2_imageView"));
    if (layoutRoot_ && !layoutId_.isEmpty()) {
        settings.setValue(QStringLiteral("layout/state/%1").arg(layoutId_),
                          Layouts::saveStates(layoutRoot_));
    }

    // 把旧布局里的格子摘出来复用，避免随旧树一起销毁
    if (layoutRoot_) {
        for (ImagePane * pane : panes_) {
            if (!pane) {
                continue;
            }
            if (pane == layoutRoot_ || layoutRoot_->isAncestorOf(pane)) {
                pane->setParent(paneStash_);
            }
        }
        layoutHost_->layout()->removeWidget(layoutRoot_);
        if (!qobject_cast<ImagePane *>(layoutRoot_)) {
            layoutRoot_->deleteLater();
        }
        layoutRoot_ = nullptr;
    }

    paneCount_ = Layouts::paneCount(spec);
    layoutId_ = spec.id;

    layoutRoot_ = Layouts::build(spec, [this](int index) { return paneFor(index); });
    auto * hostLayout = qobject_cast<QVBoxLayout *>(layoutHost_->layout());
    hostLayout->addWidget(layoutRoot_);
    layoutRoot_->show();

    for (int i = 0; i < Layouts::kMaxPanes; ++i) {
        if (i < paneCount_) {
            if (panes_[i]) {
                panes_[i]->setTopics(knownTopics_, paneTopics_[i]);
                panes_[i]->show();
            }
            if (!paneTopics_[i].isEmpty()) {
                applyTopic(i, paneTopics_[i], true);
            } else {
                ros_->subscribePane(i, ImageTopic());
                applied_[i] = AppliedTopic{};
            }
        } else {
            // 布局变小：取消订阅但记住话题，切回来还能恢复
            ros_->subscribePane(i, ImageTopic());
            applied_[i] = AppliedTopic{};
        }
    }

    if (restoreState) {
        const QVariantList states =
            settings.value(QStringLiteral("layout/state/%1").arg(spec.id)).toList();
        if (!states.isEmpty()) {
            QTimer::singleShot(0, this, [this, states]() {
                Layouts::restoreStates(layoutRoot_, states);
            });
        }
    }

    updateFrameInterval();
    updateLayoutButton();
    updateStatusBar();
}

void MainWindow::showLayoutMenu()
{
    QMenu menu(this);
    const QVector<LayoutSpec> specs = Layouts::presets();
    for (int i = 0; i < specs.size(); ++i) {
        const LayoutSpec & spec = specs.at(i);
        if (i == 0) {
            menu.addSection(QStringLiteral("EQUAL GRID"));
        } else if (spec.id.startsWith(QLatin1String("main_")) &&
                   !specs.at(i - 1).id.startsWith(QLatin1String("main_"))) {
            menu.addSection(QStringLiteral("MAIN + SIDE"));
        }

        QAction * action = menu.addAction(spec.name);
        action->setCheckable(true);
        action->setChecked(spec.id == layoutId_);
        const QString id = spec.id;
        connect(action, &QAction::triggered, this, [this, id]() { applyLayout(id, true); });
    }

    menu.addSeparator();
    QAction * custom = menu.addAction(QStringLiteral("Custom Rows / Columns…"));
    connect(custom, &QAction::triggered, this, &MainWindow::chooseCustomGrid);

    menu.exec(layoutBtn_->mapToGlobal(QPoint(0, layoutBtn_->height())));
}

void MainWindow::chooseCustomGrid()
{
    int rows = 2;
    int cols = 2;
    Layouts::parseGridId(layoutId_, rows, cols);

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Custom Grid"));

    auto * rowsSpin = new QSpinBox(&dialog);
    rowsSpin->setRange(1, 6);
    rowsSpin->setValue(rows);
    auto * colsSpin = new QSpinBox(&dialog);
    colsSpin->setRange(1, 6);
    colsSpin->setValue(cols);

    auto * form = new QFormLayout;
    form->addRow(QStringLiteral("Rows"), rowsSpin);
    form->addRow(QStringLiteral("Columns"), colsSpin);

    auto * buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto * layout = new QVBoxLayout(&dialog);
    layout->addLayout(form);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    applyLayout(Layouts::gridId(rowsSpin->value(), colsSpin->value()), true);
}

void MainWindow::updateLayoutButton()
{
    if (layoutBtn_) {
        layoutBtn_->setText(QStringLiteral("Layout: %1").arg(Layouts::byId(layoutId_).name));
    }
}

void MainWindow::scanTopics()
{
    const QVector<ImageTopic> topics = ros_->discoverTopics();

    QHash<QString, ImageTopic> index;
    QStringList names;
    names.reserve(topics.size());
    for (const ImageTopic & topic : topics) {
        index.insert(topic.name, topic);
        names.push_back(topic.name);
    }
    names.sort();
    topicIndex_ = index;

    if (topicsInitialized_ && names == knownTopics_) {
        return;
    }
    topicsInitialized_ = true;
    knownTopics_ = names;

    for (int i = 0; i < paneCount_; ++i) {
        if (panes_[i]) {
            panes_[i]->setTopics(names, paneTopics_[i]);
        }
    }
    // 话题能力（raw/compressed）变化时更新订阅，例如刚启动压缩发布者
    for (int i = 0; i < paneCount_; ++i) {
        if (!paneTopics_[i].isEmpty()) {
            applyTopic(i, paneTopics_[i], false);
        }
    }
    updateStatusBar();
}

void MainWindow::applyTopic(int pane, const QString & topic, bool force)
{
    if (pane < 0 || pane >= Layouts::kMaxPanes) {
        return;
    }

    ImageTopic info;
    info.name = topic;
    const auto it = topicIndex_.constFind(topic);
    if (it != topicIndex_.constEnd()) {
        info = it.value();
    }

    if (!force && applied_[pane].name == topic && applied_[pane].compressed == info.hasCompressed) {
        return;
    }

    if (ros_->subscribePane(pane, info)) {
        applied_[pane].name = topic;
        applied_[pane].compressed = info.hasCompressed;
        if (panes_[pane]) {
            panes_[pane]->resetFrame();  // 换了数据源，画面回到等待状态
        }
    } else {
        // 话题暂时不可订阅（还没扫描到类型），清空记录让下次扫描重试
        applied_[pane] = AppliedTopic{};
    }
}

void MainWindow::updateFrameInterval()
{
    if (frameTimer_) {
        frameTimer_->setInterval(pollIntervalForPanes(paneCount_));
    }
}

void MainWindow::chooseRecordDir()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Choose MP4 output folder"), recordDir_);
    if (!dir.isEmpty()) {
        recordDir_ = dir;
        updateStatusBar();
    }
}

void MainWindow::startRecording(int pane)
{
    if (pane < 0 || pane >= paneCount_ || recorders_[pane]) {
        return;
    }
    const QString topic = paneTopics_[pane];
    if (topic.isEmpty()) {
        panes_[pane]->setRecording(false);
        return;
    }

    QDir dir(recordDir_);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        statusBar()->showMessage(QStringLiteral("Cannot create record folder: %1").arg(recordDir_), 8000);
        panes_[pane]->setRecording(false);
        return;
    }

    QString base = topic;
    if (base.startsWith(QLatin1Char('/'))) {
        base.remove(0, 1);
    }
    base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]")), QStringLiteral("_"));
    if (base.isEmpty()) {
        base = QStringLiteral("image");
    }
    // 带上格子序号：多格订阅同一话题同时录制时文件名不会互相覆盖
    const QString file = dir.filePath(
        QStringLiteral("%1_p%2_%3.mp4")
            .arg(base)
            .arg(pane + 1)
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))));

    auto * recorder = new VideoRecorder(file, kRecordFps, this);
    recorders_[pane] = recorder;
    recorder->start();
    panes_[pane]->setRecording(true, file);
    statusBar()->showMessage(QStringLiteral("Recording: %1").arg(file), 5000);
}

void MainWindow::stopRecording(int pane)
{
    if (pane < 0 || pane >= Layouts::kMaxPanes) {
        return;
    }
    VideoRecorder * recorder = recorders_[pane];
    if (!recorder) {
        return;
    }
    recorders_[pane] = nullptr;

    recorder->requestStop();
    const QString file = recorder->filePath();
    const QString error = recorder->lastError();
    const qint64 frames = recorder->frameCount();
    recorder->deleteLater();

    if (panes_[pane]) {
        panes_[pane]->setRecording(false);
    }
    if (error.isEmpty()) {
        statusBar()->showMessage(
            QStringLiteral("Saved: %1 (%2 frames)").arg(file).arg(frames), 8000);
    } else {
        statusBar()->showMessage(error, 10000);
    }
}

void MainWindow::stopAllRecordings()
{
    for (int i = 0; i < Layouts::kMaxPanes; ++i) {
        stopRecording(i);
    }
}

void MainWindow::toggleMaximize(int pane)
{
    if (maximizedPane_ == pane) {
        exitMaximize();
        return;
    }
    enterMaximize(pane);
}

void MainWindow::enterMaximize(int pane)
{
    if (pane < 0 || pane >= paneCount_ || paneCount_ <= 1) {
        return;
    }
    if (maximizedPane_ >= 0) {
        exitMaximize();
    }
    ImagePane * target = panes_[pane];
    if (!target) {
        return;
    }

    maxParent_ = qobject_cast<QSplitter *>(target->parentWidget());
    maxIndex_ = maxParent_ ? maxParent_->indexOf(target) : -1;
    maxSizes_ = maxParent_ ? maxParent_->sizes() : QList<int>();

    target->setParent(maxHost_);
    auto * maxLayout = qobject_cast<QVBoxLayout *>(maxHost_->layout());
    maxLayout->addWidget(target);
    target->show();

    maximizedPane_ = pane;
    layoutHost_->hide();
    maxHost_->show();
}

void MainWindow::exitMaximize()
{
    if (maximizedPane_ < 0) {
        return;
    }
    ImagePane * target = panes_[maximizedPane_];
    maximizedPane_ = -1;

    if (target) {
        maxHost_->layout()->removeWidget(target);
        if (maxParent_) {
            const int index = maxIndex_ < 0 ? maxParent_->count() : maxIndex_;
            maxParent_->insertWidget(index, target);
            if (!maxSizes_.isEmpty()) {
                maxParent_->setSizes(maxSizes_);
            }
        } else if (layoutRoot_ == target) {
            layoutHost_->layout()->addWidget(target);
        }
        target->show();
    }

    maxHost_->hide();
    layoutHost_->show();
    maxParent_ = nullptr;
    maxIndex_ = -1;
    maxSizes_.clear();
}

void MainWindow::pollFrames()
{
    for (int i = 0; i < paneCount_; ++i) {
        if (!panes_[i]) {
            continue;
        }
        QImage image;
        double stamp = 0.0;
        if (!ros_->takeFrame(i, image, stamp)) {
            continue;
        }
        panes_[i]->setImage(image);
        if (recorders_[i]) {
            recorders_[i]->push(image, stamp);
        }
    }
}

void MainWindow::updateStatusBar()
{
    if (statusLabel_) {
        statusLabel_->setText(QStringLiteral("%1 panes · %2 topics · Record dir: %3")
                                  .arg(paneCount_)
                                  .arg(knownTopics_.size())
                                  .arg(recordDir_));
    }
}

void MainWindow::closeEvent(QCloseEvent * event)
{
    if (maximizedPane_ >= 0) {
        exitMaximize();
    }
    stopAllRecordings();
    saveSettings();
    ros_->stop();
    event->accept();
}
