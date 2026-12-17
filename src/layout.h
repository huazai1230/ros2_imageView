#pragma once

#include <Qt>
#include <QList>
#include <QString>
#include <QVariantList>
#include <QVector>

#include <functional>

class QWidget;

// 布局树节点：叶子表示一个格子，内部节点表示一层可拖动的 QSplitter。
// weight 是同层兄弟之间的相对权重，只用于首次构建时的初始比例。
struct LayoutNode
{
    float weight = 1.0f;
    Qt::Orientation orientation = Qt::Horizontal;  // 仅内部节点使用
    QVector<LayoutNode> children;                  // 为空即叶子

    bool isLeaf() const { return children.isEmpty(); }
};

struct LayoutSpec
{
    QString id;
    QString name;
    LayoutNode root;
    bool custom = false;  // 由“自定义行列”生成
};

namespace Layouts
{
// 格子池上限：6x6（自定义行列可超过 3）
constexpr int kMaxPanes = 36;

// 预设：等大网格 + 主画面 / 小画面组合
QVector<LayoutSpec> presets();

// id 形如 "grid_3x2"、"main_1_5"；无法识别时回退到 2x2
LayoutSpec byId(const QString & id);

int paneCount(const LayoutSpec & spec);

// 解析 "grid_RxC"；不合法返回 false 且不改写入参
bool parseGridId(const QString & id, int & rows, int & cols);
QString gridId(int rows, int cols);

// 按布局树构建控件，叶子由 leafFactory(格子序号) 提供，
// 序号按从左到右、从上到下递增。
QWidget * build(const LayoutSpec & spec,
                const std::function<QWidget *(int)> & leafFactory);

// 保存/恢复各层分隔条比例（前序遍历顺序，树结构由布局 id 决定）
QVariantList saveStates(QWidget * root);
void restoreStates(QWidget * root, const QVariantList & states);
}  // namespace Layouts
