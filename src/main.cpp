#include "main_window.h"

#include <QApplication>
#include <QColor>
#include <QPalette>

#include <rclcpp/rclcpp.hpp>

int main(int argc, char * argv[])
{
    // ROS 2 先初始化，Qt 后初始化（Qt 会修改 argc/argv）
    rclcpp::init(argc, argv);

    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("ros2_imageView"));
    app.setOrganizationName(QStringLiteral("rov"));
    app.setStyle(QStringLiteral("Fusion"));

    // 轻量深色主题，减少大面积亮度、突出图像
    QPalette palette = app.palette();
    const QColor base(24, 27, 31);
    const QColor panel(33, 37, 42);
    const QColor text(226, 230, 234);
    palette.setColor(QPalette::Window, base);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, panel);
    palette.setColor(QPalette::AlternateBase, base);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, panel);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::ToolTipBase, panel);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Highlight, QColor(64, 132, 214));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    app.setPalette(palette);

    MainWindow window;
    window.show();

    const int ret = app.exec();
    rclcpp::shutdown();
    return ret;
}
