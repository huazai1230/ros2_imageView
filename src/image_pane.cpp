#include "image_pane.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

ImageCanvas::ImageCanvas(QWidget * parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QSize ImageCanvas::minimumSizeHint() const
{
    return QSize(160, 120);
}

void ImageCanvas::setImage(const QImage & image)
{
    if (image.isNull()) {
        return;
    }
    image_ = image;
    update();
}

void ImageCanvas::clear()
{
    image_ = QImage();
    update();
}

void ImageCanvas::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor(12, 14, 17));

    if (image_.isNull()) {
        painter.setPen(QColor(110, 120, 130));
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("No Image"));
        return;
    }

    const QSize target = image_.size().scaled(size(), Qt::KeepAspectRatio);
    QRect targetRect(QPoint(0, 0), target);
    targetRect.moveCenter(rect().center());
    painter.drawImage(targetRect, image_);
}

void ImageCanvas::mouseDoubleClickEvent(QMouseEvent * event)
{
    QWidget::mouseDoubleClickEvent(event);
    emit doubleClicked();
}

ImagePane::ImagePane(int index, QWidget * parent)
    : QFrame(parent)
    , index_(index)
{
    setObjectName(QStringLiteral("imagePane"));

    combo_ = new QComboBox(this);
    combo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo_->setMinimumContentsLength(10);
    combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    combo_->addItem(QStringLiteral("— Select Topic —"), QString());

    refreshBtn_ = new QToolButton(this);
    refreshBtn_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    refreshBtn_->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    refreshBtn_->setToolTip(QStringLiteral("Rescan topics and resubscribe this pane"));

    recordBtn_ = new QToolButton(this);
    recordBtn_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    recordBtn_->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    recordBtn_->setCheckable(true);
    recordBtn_->setToolTip(QStringLiteral("Record to MP4"));
    recordBtn_->setEnabled(false);

    statusLabel_ = new QLabel(this);
    statusLabel_->setText(QStringLiteral("Waiting"));
    statusLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    statusLabel_->setStyleSheet(QStringLiteral("color: #8b949e;"));

    auto * header = new QHBoxLayout();
    header->setContentsMargins(6, 4, 6, 4);
    header->setSpacing(4);
    header->addWidget(combo_, 1);
    header->addWidget(statusLabel_, 0);
    header->addWidget(refreshBtn_, 0);
    header->addWidget(recordBtn_, 0);

    canvas_ = new ImageCanvas(this);

    auto * root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addLayout(header);
    root->addWidget(canvas_, 1);

    applyFrameStyle();

    connect(combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updateRecordButton();
        emit topicActivated(index_, currentTopic());
    });
    connect(refreshBtn_, &QToolButton::clicked, this,
            [this]() { emit refreshRequested(index_); });
    connect(recordBtn_, &QToolButton::toggled, this,
            [this](bool on) { emit recordToggled(index_, on); });
    connect(canvas_, &ImageCanvas::doubleClicked, this,
            [this]() { emit maximizeToggled(index_); });
}

QString ImagePane::currentTopic() const
{
    return combo_->currentData().toString();
}

void ImagePane::setTopics(const QStringList & topics, const QString & current)
{
    QSignalBlocker blocker(combo_);
    combo_->clear();
    combo_->addItem(QStringLiteral("— Select Topic —"), QString());
    for (const QString & topic : topics) {
        combo_->addItem(topic, topic);
    }
    if (!current.isEmpty() && !topics.contains(current)) {
        combo_->addItem(current + QStringLiteral(" (no publisher)"), current);
    }

    int index = 0;
    if (!current.isEmpty()) {
        const int found = combo_->findData(current);
        if (found >= 0) {
            index = found;
        }
    }
    combo_->setCurrentIndex(index);
    updateRecordButton();
}

void ImagePane::setImage(const QImage & image)
{
    if (image.isNull()) {
        return;
    }

    const bool sizeChanged = (image.size() != imageSize_);
    imageSize_ = image.size();
    canvas_->setImage(image);
    hasImage_ = true;
    updateRecordButton();
    ++frameCount_;
    ++totalFrames_;

    if (!fpsTimer_.isValid()) {
        fpsTimer_.start();
    }
    const qint64 elapsedMs = fpsTimer_.elapsed();
    if (elapsedMs >= 500) {
        fps_ = frameCount_ * 1000.0 / static_cast<double>(elapsedMs);
        frameCount_ = 0;
        fpsTimer_.restart();
        updateStatus();
    } else if (sizeChanged || statusLabel_->text() == QLatin1String("Waiting")) {
        updateStatus();
    }
}

void ImagePane::resetFrame()
{
    hasImage_ = false;
    imageSize_ = QSize();
    fps_ = 0.0;
    frameCount_ = 0;
    fpsTimer_.invalidate();
    statusLabel_->setText(QStringLiteral("Waiting"));
    canvas_->clear();
    updateRecordButton();
}

void ImagePane::setRecording(bool on, const QString & filePath)
{
    recording_ = on;
    {
        QSignalBlocker blocker(recordBtn_);
        recordBtn_->setChecked(on);
    }
    recordBtn_->setIcon(
        style()->standardIcon(on ? QStyle::SP_MediaStop : QStyle::SP_MediaPlay));
    recordBtn_->setToolTip(
        on ? QStringLiteral("Stop and save: %1").arg(filePath)
           : QStringLiteral("Record to MP4"));
    updateRecordButton();
    applyFrameStyle();
}

void ImagePane::applyFrameStyle()
{
    // 录制中绿色描边，未录制灰色
    const QString border = recording_ ? QStringLiteral("#2ee06a") : QStringLiteral("#323941");
    setStyleSheet(QStringLiteral(
                      "QFrame#imagePane { border: %1px solid %2; border-radius: 4px; "
                      "background: #1e2227; }")
                      .arg(recording_ ? 2 : 1)
                      .arg(border));
}

void ImagePane::updateRecordButton()
{
    // 没有画面时不能开始录制；录制中始终允许停止
    recordBtn_->setEnabled(recording_ || (!currentTopic().isEmpty() && hasImage_));
}

void ImagePane::updateStatus()
{
    QString text;
    if (!imageSize_.isEmpty()) {
        text = QStringLiteral("%1×%2").arg(imageSize_.width()).arg(imageSize_.height());
    }
    if (fps_ > 0.0) {
        if (!text.isEmpty()) {
            text += QStringLiteral("  ");
        }
        text += QStringLiteral("%1 fps").arg(fps_, 0, 'f', 1);
    }
    statusLabel_->setText(text.isEmpty() ? QStringLiteral("Waiting") : text);
}
