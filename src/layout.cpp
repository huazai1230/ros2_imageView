#include "layout.h"

#include <QSplitter>
#include <QWidget>

#include <algorithm>

namespace
{
LayoutNode leaf(float weight = 1.0f)
{
    LayoutNode node;
    node.weight = weight;
    return node;
}

LayoutNode split(Qt::Orientation orientation, QVector<LayoutNode> children, float weight = 1.0f)
{
    LayoutNode node;
    node.weight = weight;
    node.orientation = orientation;
    node.children = std::move(children);
    return node;
}

int countLeaves(const LayoutNode & node)
{
    if (node.isLeaf()) {
        return 1;
    }
    int total = 0;
    for (const LayoutNode & child : node.children) {
        total += countLeaves(child);
    }
    return total;
}

// 等大网格：单行 / 单列时不插中间层，避免多余的分隔条
LayoutNode gridNode(int rows, int cols)
{
    rows = std::clamp(rows, 1, 6);
    cols = std::clamp(cols, 1, 6);

    if (rows == 1 && cols == 1) {
        return leaf();
    }
    if (rows == 1) {
        QVector<LayoutNode> cells;
        cells.reserve(cols);
        for (int c = 0; c < cols; ++c) {
            cells.push_back(leaf());
        }
        return split(Qt::Horizontal, cells);
    }
    if (cols == 1) {
        QVector<LayoutNode> cells;
        cells.reserve(rows);
        for (int r = 0; r < rows; ++r) {
            cells.push_back(leaf());
        }
        return split(Qt::Vertical, cells);
    }

    QVector<LayoutNode> rowNodes;
    rowNodes.reserve(rows);
    for (int r = 0; r < rows; ++r) {
        QVector<LayoutNode> cells;
        cells.reserve(cols);
        for (int c = 0; c < cols; ++c) {
            cells.push_back(leaf());
        }
        rowNodes.push_back(split(Qt::Horizontal, cells));
    }
    return split(Qt::Vertical, rowNodes);
}

QWidget * buildNode(const LayoutNode & node,
                    const std::function<QWidget *(int)> & leafFactory,
                    int & nextLeaf)
{
    if (node.isLeaf()) {
        return leafFactory(nextLeaf++);
    }

    auto * splitter = new QSplitter(node.orientation);
    splitter->setChildrenCollapsible(false);

    float total = 0.0f;
    for (const LayoutNode & child : node.children) {
        total += child.weight;
    }

    QList<int> sizes;
    for (const LayoutNode & child : node.children) {
        splitter->addWidget(buildNode(child, leafFactory, nextLeaf));
        sizes.push_back(total > 0.0f
                            ? static_cast<int>(child.weight / total * 1000.0f)
                            : 1000 / static_cast<int>(node.children.size()));
    }
    splitter->setSizes(sizes);
    return splitter;
}

void walkSplitters(QWidget * root, const std::function<void(QSplitter *)> & visit)
{
    auto * splitter = qobject_cast<QSplitter *>(root);
    if (!splitter) {
        return;
    }
    visit(splitter);
    for (int i = 0; i < splitter->count(); ++i) {
        walkSplitters(splitter->widget(i), visit);
    }
}

LayoutSpec makeSpec(const QString & id, const QString & name, LayoutNode root, bool custom)
{
    LayoutSpec spec;
    spec.id = id;
    spec.name = name;
    spec.root = std::move(root);
    spec.custom = custom;
    return spec;
}
}  // namespace

namespace Layouts
{
QVector<LayoutSpec> presets()
{
    QVector<LayoutSpec> result;

    const int grids[][2] = {
        {1, 1}, {1, 2}, {2, 1}, {2, 2}, {1, 3}, {3, 1}, {2, 3}, {3, 2}, {3, 3}};
    for (const auto & size : grids) {
        const int rows = size[0];
        const int cols = size[1];
        result.push_back(makeSpec(gridId(rows, cols),
                                  QStringLiteral("%1 × %2").arg(rows).arg(cols),
                                  gridNode(rows, cols), false));
    }

    // 主画面 + 侧栏小画面，主画面权重 2
    const int sideCounts[] = {2, 3, 5};
    for (const int sideCount : sideCounts) {
        QVector<LayoutNode> side;
        side.reserve(sideCount);
        for (int i = 0; i < sideCount; ++i) {
            side.push_back(leaf());
        }
        result.push_back(makeSpec(QStringLiteral("main_1_%1").arg(sideCount),
                                  QStringLiteral("1 + %1").arg(sideCount),
                                  split(Qt::Horizontal, {leaf(2.0f), split(Qt::Vertical, side)}),
                                  false));
    }

    return result;
}

LayoutSpec byId(const QString & id)
{
    int rows = 0;
    int cols = 0;
    if (parseGridId(id, rows, cols)) {
        return makeSpec(gridId(rows, cols),
                        QStringLiteral("%1 × %2").arg(rows).arg(cols),
                        gridNode(rows, cols), true);
    }

    for (const LayoutSpec & spec : presets()) {
        if (spec.id == id) {
            return spec;
        }
    }
    return byId(QStringLiteral("grid_2x2"));
}

int paneCount(const LayoutSpec & spec)
{
    return countLeaves(spec.root);
}

bool parseGridId(const QString & id, int & rows, int & cols)
{
    if (!id.startsWith(QLatin1String("grid_"))) {
        return false;
    }
    const QString rest = id.mid(5);
    const int sep = rest.indexOf(QLatin1Char('x'));
    if (sep <= 0 || sep >= rest.size() - 1) {
        return false;
    }
    bool rowsOk = false;
    bool colsOk = false;
    const int parsedRows = rest.left(sep).toInt(&rowsOk);
    const int parsedCols = rest.mid(sep + 1).toInt(&colsOk);
    if (!rowsOk || !colsOk || parsedRows < 1 || parsedRows > 6 || parsedCols < 1 ||
        parsedCols > 6) {
        return false;
    }
    rows = parsedRows;
    cols = parsedCols;
    return true;
}

QString gridId(int rows, int cols)
{
    return QStringLiteral("grid_%1x%2").arg(rows).arg(cols);
}

QWidget * build(const LayoutSpec & spec, const std::function<QWidget *(int)> & leafFactory)
{
    int nextLeaf = 0;
    return buildNode(spec.root, leafFactory, nextLeaf);
}

QVariantList saveStates(QWidget * root)
{
    QVariantList states;
    walkSplitters(root, [&states](QSplitter * splitter) {
        states.append(splitter->saveState());
    });
    return states;
}

void restoreStates(QWidget * root, const QVariantList & states)
{
    int index = 0;
    walkSplitters(root, [&states, &index](QSplitter * splitter) {
        if (index >= states.size()) {
            return;
        }
        const QByteArray state = states.at(index++).toByteArray();
        if (!state.isEmpty()) {
            splitter->restoreState(state);
        }
    });
}
}  // namespace Layouts
