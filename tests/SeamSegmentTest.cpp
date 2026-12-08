#include <QtTest>
#include <QPointer>
#include <QSplitterHandle>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <QLineEdit>
#include "DockSplitter.h"

using ads::CDockSplitter;

struct PlainHandleSplitter : CDockSplitter
{
    explicit PlainHandleSplitter(Qt::Orientation o) : CDockSplitter(o) {}
    QSplitterHandle* createHandle() override { return new QSplitterHandle(orientation(), this); }
};

class SeamSegmentTest : public QObject
{
    Q_OBJECT

    static QWidget* panel(int width = 80, int height = 70)
    {
        auto* w = new QWidget;
        w->setMinimumSize(width, height);
        return w;
    }

    static CDockSplitter* split(Qt::Orientation orientation, std::initializer_list<QWidget*> widgets)
    {
        auto* s = new CDockSplitter(orientation);
        s->setChildrenCollapsible(false);
        for (auto* w : widgets) s->addWidget(w);
        return s;
    }

    static void send(QWidget* target, QEvent::Type type, const QPoint& global, Qt::MouseButton button,
                     Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers)
    {
        QMouseEvent event(type, target->mapFromGlobal(global), global, button, buttons, modifiers);
        QApplication::sendEvent(target, &event);
    }

    static void move(QWidget* target, const QPoint& global, Qt::MouseButtons buttons,
                     Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        send(target, QEvent::MouseMove, global, Qt::NoButton, buttons, modifiers);
    }

    static void press(QWidget* target, const QPoint& global, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        send(target, QEvent::MouseButtonPress, global, Qt::LeftButton, Qt::LeftButton, modifiers);
    }

    static void release(QWidget* target, const QPoint& global, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        send(target, QEvent::MouseButtonRelease, global, Qt::LeftButton, Qt::NoButton, modifiers);
    }

    static CDockSplitter* rowAt(CDockSplitter& root, int i) { return qobject_cast<CDockSplitter*>(root.widget(i)); }

    static void showRows(CDockSplitter& root, const QList<QList<int>>& sizes)
    {
        for (const auto& row : sizes)
        {
            auto* r = new CDockSplitter(Qt::Horizontal);
            r->setChildrenCollapsible(false);
            for (int k = 0; k < row.size(); ++k) r->addWidget(panel());
            root.addWidget(r);
        }
        root.setChildrenCollapsible(false);
        root.resize(640, 480);
        root.show();
        QTest::qWait(10);
        for (int i = 0; i < sizes.size(); ++i) rowAt(root, i)->setSizes(sizes[i]);
        QTest::qWait(10);
    }

    static QPoint origin(const QWidget* w) { return w->mapToGlobal(QPoint()); }
    static QPoint center(const QWidget* w) { return w->mapToGlobal(w->rect().center()); }

    static QRgb pixel(QWidget* w, const QPoint& local)
    {
        const QImage image = w->grab().toImage();
        return image.pixelColor(local * image.devicePixelRatio()).rgba();
    }

    static QRgb highlight(QWidget* w)
    {
        return w->palette().color(QPalette::Active, QPalette::Highlight).rgba();
    }

    struct Grid
    {
        CDockSplitter root{Qt::Vertical};
        QWidget* tl = panel();
        QWidget* tr = panel();
        QWidget* bl = panel();
        QWidget* br = panel();
        CDockSplitter* top = split(Qt::Horizontal, {tl, tr});
        CDockSplitter* bottom = split(Qt::Horizontal, {bl, br});

        Grid()
        {
            root.setChildrenCollapsible(false);
            root.addWidget(top);
            root.addWidget(bottom);
            root.resize(640, 480);
            root.show();
            QTest::qWait(10);
        }

        QSplitterHandle* seam() const { return root.handle(1); }
        QPoint leftHalf() const { return QPoint(origin(seam()).x() + 40, center(seam()).y()); }
        QPoint rightHalf() const { return QPoint(origin(seam()).x() + seam()->width() - 40, center(seam()).y()); }
    };

    static QSplitterHandle* dragSegment(QSplitterHandle* handle, const QPoint& start, const QPoint& delta)
    {
        press(handle, start);
        move(handle, start + delta, Qt::LeftButton);
        QCoreApplication::processEvents();
        return qobject_cast<QSplitterHandle*>(QWidget::mouseGrabber());
    }

private slots:
    void leftSegmentRotatesGridInPlace()
    {
        Grid g;
        auto* seam = g.seam();
        const int seamY = origin(seam).y();
        const int crossX = origin(g.top->handle(1)).x();
        const QPoint start = g.leftHalf();
        press(seam, start);
        move(seam, start + QPoint(0, 30), Qt::LeftButton);
        QCOMPARE(g.root.orientation(), Qt::Vertical);
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Horizontal);
        QCOMPARE(g.root.handle(1), seam);
        QCOMPARE(g.top->orientation(), Qt::Vertical);
        QCOMPARE(g.top->widget(0), g.tl);
        QCOMPARE(g.top->widget(1), g.bl);
        QCOMPARE(g.bottom->widget(0), g.tr);
        QCOMPARE(g.bottom->widget(1), g.br);
        auto* left = g.top->handle(1);
        QCOMPARE(QWidget::mouseGrabber(), left);
        QCOMPARE(origin(left).y(), seamY + 30);
        QCOMPARE(origin(g.bottom->handle(1)).y(), seamY);
        QCOMPARE(origin(g.root.handle(1)).x(), crossX);
        move(left, start + QPoint(0, 40), Qt::LeftButton);
        QCOMPARE(origin(left).y(), seamY + 40);
        release(left, start + QPoint(0, 40));
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
        QCOMPARE(origin(g.bottom->handle(1)).y(), seamY);
        QVERIFY(g.tl->isVisible() && g.tr->isVisible() && g.bl->isVisible() && g.br->isVisible());
    }

    void rightSegmentSnapAndRotateBack()
    {
        Grid g;
        const int seamY = origin(g.seam()).y();
        const QPoint start = g.rightHalf();
        auto* right = dragSegment(g.seam(), start, QPoint(0, 30));
        QCOMPARE(right, g.bottom->handle(1));
        release(right, start + QPoint(0, 30));
        QCOMPARE(origin(g.bottom->handle(1)).y(), seamY + 30);
        QCOMPARE(origin(g.top->handle(1)).y(), seamY);

        auto* left = g.top->handle(1);
        const QPoint leftStart = center(left);
        press(left, leftStart);
        move(left, leftStart + QPoint(0, 24), Qt::LeftButton);
        QCOMPARE(origin(left).y(), seamY + 30);
        QCOMPARE(pixel(g.bottom->handle(1), QPoint(1, 0)), highlight(left));
        release(left, leftStart + QPoint(0, 24));
        QCOMPARE(origin(left).y(), seamY + 30);

        const QPoint again = center(left);
        press(left, again, Qt::ControlModifier);
        move(left, again + QPoint(0, -4), Qt::LeftButton, Qt::ControlModifier);
        release(left, again + QPoint(0, -4), Qt::ControlModifier);
        QCOMPARE(origin(left).y(), seamY + 26);

        auto* rootSeam = g.root.handle(1);
        const QPoint vertical = QPoint(center(rootSeam).x(), origin(rootSeam).y() + 30);
        press(rootSeam, vertical);
        move(rootSeam, vertical + QPoint(20, 0), Qt::LeftButton);
        QCoreApplication::processEvents();
        release(rootSeam, vertical + QPoint(20, 0));
        QCOMPARE(g.root.orientation(), Qt::Horizontal);

        const QPoint snapStart = center(left);
        press(left, snapStart);
        move(left, snapStart + QPoint(0, 2), Qt::LeftButton);
        release(left, snapStart + QPoint(0, 2));
        QCOMPARE(origin(left).y(), origin(g.bottom->handle(1)).y());

        const QPoint back = QPoint(center(rootSeam).x(), origin(rootSeam).y() + 30);
        auto* moved = dragSegment(rootSeam, back, QPoint(25, 0));
        QCOMPARE(g.root.orientation(), Qt::Vertical);
        QVERIFY(moved);
        release(moved, back + QPoint(25, 0));
    }

    void clickWithoutDragKeepsTree()
    {
        Grid g;
        auto* seam = g.seam();
        const QPoint start = g.leftHalf();
        press(seam, start);
        move(seam, start + QPoint(0, 1), Qt::LeftButton);
        release(seam, start + QPoint(0, 1));
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Vertical);

        press(seam, start);
        move(seam, start + QPoint(0, 1), Qt::NoButton);
        move(seam, start + QPoint(0, 40), Qt::LeftButton);
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Vertical);
    }

    void hoverHighlightsOnlyTheSegment()
    {
        Grid g;
        auto* seam = g.seam();
        const QPoint left = g.leftHalf();
        const QPoint leftLocal(seam->mapFromGlobal(left).x(), 0);
        const QPoint rightLocal(seam->mapFromGlobal(g.rightHalf()).x(), 0);
        move(seam, left, Qt::NoButton);
        QTRY_COMPARE(pixel(seam, leftLocal), highlight(seam));
        QVERIFY(pixel(seam, rightLocal) != highlight(seam));
        move(seam, left, Qt::NoButton, Qt::ShiftModifier);
        QTRY_COMPARE(pixel(seam, rightLocal), highlight(seam));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(seam, &leave);
        QTRY_VERIFY(pixel(seam, leftLocal) != highlight(seam));
    }

    void shiftDragMovesTheAlignedLine()
    {
        CDockSplitter root(Qt::Vertical);
        const QList<CDockSplitter*> rows{split(Qt::Horizontal, {panel(), panel()}),
                                         split(Qt::Horizontal, {panel(), panel()}),
                                         split(Qt::Horizontal, {panel(), panel(300)})};
        for (auto* r : rows) root.addWidget(r);
        root.resize(640, 480);
        root.show();
        for (auto* r : rows) r->setSizes({320, 320});
        QTest::qWait(10);
        auto* topSeam = rows[0]->handle(1);
        const int x = origin(topSeam).x();
        const QPoint start = center(topSeam);
        move(topSeam, start, Qt::NoButton, Qt::ShiftModifier);
        press(topSeam, start, Qt::ShiftModifier);
        move(topSeam, start + QPoint(-40, 0), Qt::LeftButton, Qt::ShiftModifier);
        for (auto* r : rows) QCOMPARE(origin(r->handle(1)).x(), x - 40);
        move(topSeam, start + QPoint(200, 0), Qt::LeftButton, Qt::ShiftModifier);
        release(topSeam, start + QPoint(200, 0), Qt::ShiftModifier);
        const int stop = origin(rows[2]->handle(1)).x();
        QVERIFY(stop < x + 200);
        for (auto* r : rows) QCOMPARE(origin(r->handle(1)).x(), stop);
        QCOMPARE(root.orientation(), Qt::Vertical);
    }

    void shiftDragOnLongSeamMovesWholeLine()
    {
        Grid g;
        auto* seam = g.seam();
        const int y = origin(seam).y();
        const QPoint start = g.leftHalf();
        press(seam, start, Qt::ShiftModifier);
        move(seam, start + QPoint(0, 30), Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::processEvents();
        release(seam, start + QPoint(0, 30), Qt::ShiftModifier);
        QCOMPARE(g.root.orientation(), Qt::Vertical);
        QCOMPARE(origin(seam).y(), y + 30);
        QCOMPARE(g.top->orientation(), Qt::Horizontal);
    }

    void extraSiblingGetsAHost()
    {
        CDockSplitter root(Qt::Vertical);
        auto* top = split(Qt::Horizontal, {panel(), panel()});
        auto* bottom = split(Qt::Horizontal, {panel(), panel()});
        auto* extra = panel();
        root.addWidget(top);
        root.addWidget(bottom);
        root.addWidget(extra);
        root.resize(640, 600);
        root.show();
        QTest::qWait(10);
        const int span = top->height() + root.handleWidth() + bottom->height();
        const int extraHeight = extra->height();
        const QPoint start(origin(root.handle(1)).x() + 40, center(root.handle(1)).y());
        auto* left = dragSegment(root.handle(1), start, QPoint(0, 20));
        QVERIFY(left);
        release(left, start + QPoint(0, 20));
        QCOMPARE(root.count(), 2);
        auto* host = qobject_cast<CDockSplitter*>(root.widget(0));
        QVERIFY(host);
        QCOMPARE(host->orientation(), Qt::Horizontal);
        QCOMPARE(host->widget(0), top);
        QCOMPARE(host->widget(1), bottom);
        QCOMPARE(root.widget(1), extra);
        QCOMPARE(host->height(), span);
        QCOMPARE(extra->height(), extraHeight);
    }

    void groupsOfSeveralPanelsAreWrapped()
    {
        CDockSplitter root(Qt::Vertical);
        auto *a = panel(), *b = panel(), *c = panel(), *d = panel(), *e = panel(), *f = panel();
        auto* top = split(Qt::Horizontal, {a, b, c});
        auto* bottom = split(Qt::Horizontal, {d, e, f});
        root.addWidget(top);
        root.addWidget(bottom);
        root.resize(700, 480);
        root.show();
        QTest::qWait(10);
        const int topTotal = top->sizes()[0] + top->sizes()[1] + top->sizes()[2];
        top->setSizes({200, 200, topTotal - 400});
        const int bottomTotal = bottom->sizes()[0] + bottom->sizes()[1] + bottom->sizes()[2];
        const int x = top->handle(2)->x();
        bottom->setSizes({x, 140, bottomTotal - x - 140});
        QTest::qWait(10);
        QCOMPARE(origin(top->handle(2)).x(), origin(bottom->handle(1)).x());
        const QPoint start(origin(root.handle(1)).x() + 40, center(root.handle(1)).y());
        auto* left = dragSegment(root.handle(1), start, QPoint(0, 20));
        QVERIFY(left);
        release(left, start + QPoint(0, 20));
        QCOMPARE(root.orientation(), Qt::Horizontal);
        auto* leftGroup = qobject_cast<CDockSplitter*>(top->widget(0));
        QVERIFY(leftGroup);
        QCOMPARE(leftGroup->widget(0), a);
        QCOMPARE(leftGroup->widget(1), b);
        QCOMPARE(top->widget(1), d);
        QCOMPARE(bottom->widget(0), c);
        auto* rightGroup = qobject_cast<CDockSplitter*>(bottom->widget(1));
        QVERIFY(rightGroup);
        QCOMPARE(rightGroup->widget(0), e);
        QCOMPARE(rightGroup->widget(1), f);
        QCOMPARE(a->height(), b->height());
    }

    void middleSegmentSplitsTwice()
    {
        CDockSplitter root(Qt::Vertical);
        auto *a = panel(), *b = panel(), *c = panel(), *d = panel(), *e = panel(), *f = panel();
        root.addWidget(split(Qt::Horizontal, {a, b, c}));
        root.addWidget(split(Qt::Horizontal, {d, e, f}));
        root.resize(660, 480);
        root.show();
        QTest::qWait(10);
        const int aHeight = a->height(), cHeight = c->height(), bHeight = b->height();
        const QPoint start(center(b).x(), center(root.handle(1)).y());
        move(root.handle(1), start, Qt::NoButton);
        auto* middle = dragSegment(root.handle(1), start, QPoint(0, 25));
        QVERIFY(middle);
        release(middle, start + QPoint(0, 25));
        QCOMPARE(a->height(), aHeight);
        QCOMPARE(c->height(), cHeight);
        QCOMPARE(b->height(), bHeight + 25);
        QCOMPARE(e->height() + b->height(), d->height() + a->height());
    }

    void closedPanelWrappersAreLookedThrough()
    {
        CDockSplitter root(Qt::Vertical);
        auto *a = panel(), *b = panel(), *c = panel(), *d = panel();
        auto* closedInner = panel();
        auto* closedOuter = panel();
        auto* row = split(Qt::Horizontal, {a, b});
        auto* inner = split(Qt::Vertical, {row, closedInner});
        auto* outer = split(Qt::Horizontal, {inner, closedOuter});
        closedInner->hide();
        closedOuter->hide();
        root.addWidget(outer);
        root.addWidget(split(Qt::Horizontal, {c, d}));
        root.resize(640, 480);
        root.show();
        QTest::qWait(10);
        const QPoint start(origin(root.handle(1)).x() + 40, center(root.handle(1)).y());
        auto* left = dragSegment(root.handle(1), start, QPoint(0, 20));
        QVERIFY(left);
        release(left, start + QPoint(0, 20));
        QCOMPARE(root.orientation(), Qt::Horizontal);
        QCOMPARE(row->widget(0), a);
        QCOMPARE(row->widget(1), c);
        QCOMPARE(row->parentWidget(), inner);
        QVERIFY(closedInner->isHidden());
        QVERIFY(closedOuter->isHidden());
        QCOMPARE(a->width(), c->width());
    }

    void hiddenPanelInsideTheRowIsCarried()
    {
        CDockSplitter root(Qt::Vertical);
        auto *closed = panel(), *a = panel(), *b = panel(), *c = panel(), *d = panel();
        auto* top = split(Qt::Horizontal, {closed, a, b});
        closed->hide();
        root.addWidget(top);
        root.addWidget(split(Qt::Horizontal, {c, d}));
        root.resize(640, 480);
        root.show();
        QTest::qWait(10);
        QCOMPARE(origin(top->handle(2)).x(), origin(qobject_cast<QSplitter*>(root.widget(1))->handle(1)).x());
        const QPoint start(origin(root.handle(1)).x() + 40, center(root.handle(1)).y());
        auto* left = dragSegment(root.handle(1), start, QPoint(0, 20));
        QVERIFY(left);
        release(left, start + QPoint(0, 20));
        auto* group = qobject_cast<CDockSplitter*>(top->widget(0));
        QVERIFY(group);
        QCOMPARE(group->widget(0), closed);
        QCOMPARE(group->widget(1), a);
        QVERIFY(closed->isHidden());
        QVERIFY(a->isVisible());
    }

    void seamsWithoutCrossingsDragWhole_data()
    {
        QTest::addColumn<int>("shape");
        QTest::newRow("hidden-neighbour") << 0;
        QTest::newRow("same-orientation") << 1;
        QTest::newRow("panel-neighbour") << 2;
        QTest::newRow("single-visible-panel") << 3;
        QTest::newRow("hidden-partner-handle") << 4;
        QTest::newRow("misaligned") << 5;
        QTest::newRow("perpendicular-only-above") << 6;
        QTest::newRow("same-direction-through-wrapper") << 7;
        QTest::newRow("same-direction-hidden-edge") << 8;
        QTest::newRow("same-direction-empty") << 9;
    }

    void seamsWithoutCrossingsDragWhole()
    {
        QFETCH(int, shape);
        CDockSplitter root(Qt::Vertical);
        auto* bottom = split(Qt::Horizontal, {panel(), panel()});
        CDockSplitter* top = nullptr;
        int index = 1;
        switch (shape)
        {
        case 0:
        {
            root.addWidget(split(Qt::Horizontal, {panel(), panel()}));
            auto* closed = panel();
            root.addWidget(closed);
            closed->hide();
            index = 2;
            break;
        }
        case 1: root.addWidget(split(Qt::Vertical, {panel(), panel()})); break;
        case 2: root.addWidget(panel()); break;
        case 3:
        {
            auto* closed = panel();
            root.addWidget(split(Qt::Horizontal, {panel(), closed}));
            closed->hide();
            break;
        }
        case 4:
        {
            root.addWidget(split(Qt::Horizontal, {panel(), panel()}));
            bottom->widget(1)->hide();
            break;
        }
        case 7:
        {
            auto* closed = panel();
            auto* inner = split(Qt::Vertical, {split(Qt::Horizontal, {panel(), panel()}), panel()});
            root.addWidget(split(Qt::Horizontal, {inner, closed}));
            closed->hide();
            break;
        }
        case 8:
        {
            auto* closed = panel();
            root.addWidget(split(Qt::Vertical, {split(Qt::Horizontal, {panel(), panel()}), panel(), closed}));
            closed->hide();
            break;
        }
        case 9:
            root.addWidget(new CDockSplitter(Qt::Vertical));
            break;
        case 6:
            root.addWidget(split(Qt::Horizontal, {panel(), panel()}));
            delete bottom;
            bottom = split(Qt::Vertical, {panel(), panel()});
            break;
        default:
            top = split(Qt::Horizontal, {panel(), panel()});
            root.addWidget(top);
        }
        root.addWidget(bottom);
        root.resize(640, 480);
        root.show();
        QList<int> equal;
        for (int i = 0; i < root.count(); ++i) equal.append(240);
        root.setSizes(equal);
        if (top) top->setSizes({200, 440});
        QTest::qWait(10);
        auto* seam = root.handle(index);
        QVERIFY(seam->isVisible());
        const int y = origin(seam).y();
        const QPoint start(origin(seam).x() + 40, center(seam).y());
        press(seam, start);
        move(seam, start + QPoint(0, 20), Qt::LeftButton);
        QCoreApplication::processEvents();
        release(seam, start + QPoint(0, 20));
        QCOMPARE(root.orientation(), Qt::Vertical);
        if (shape != 9) QCOMPARE(origin(seam).y(), y + 20);
    }

    void rebuildIsSkippedWhenTheHandleIsGone()
    {
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* root = split(Qt::Vertical, {split(Qt::Horizontal, {panel(), panel()}),
                                          split(Qt::Horizontal, {panel(), panel()})});
        layout->addWidget(root);
        window.resize(640, 480);
        window.show();
        QTest::qWait(10);
        auto* seam = root->handle(1);
        const QPoint start(origin(seam).x() + 40, center(seam).y());
        press(seam, start);
        move(seam, start + QPoint(0, 20), Qt::LeftButton);
        delete root;
        QCoreApplication::processEvents();
        QVERIFY(window.isVisible());
    }

    void eventsDuringRebuildAreIgnored()
    {
        Grid g;
        auto* seam = g.seam();
        const int seamY = origin(seam).y();
        const QPoint start = g.leftHalf();
        press(seam, start);
        move(seam, start + QPoint(0, 20), Qt::LeftButton);
        press(seam, start + QPoint(0, 50));
        move(seam, start + QPoint(0, 50), Qt::LeftButton);
        send(seam, QEvent::MouseButtonRelease, start + QPoint(0, 40), Qt::RightButton, Qt::LeftButton, Qt::NoModifier);
        QCOMPARE(g.root.orientation(), Qt::Vertical);
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Horizontal);
        auto* left = g.top->handle(1);
        QCOMPARE(QWidget::mouseGrabber(), left);
        QCOMPARE(origin(left).y(), seamY + 20);
        release(left, start + QPoint(0, 20));
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void rightToLeftColumnsRotate()
    {
        CDockSplitter root(Qt::Horizontal);
        root.setLayoutDirection(Qt::RightToLeft);
        auto *a = panel(), *b = panel(), *c = panel(), *d = panel();
        auto* first = split(Qt::Vertical, {a, b});
        auto* second = split(Qt::Vertical, {c, d});
        root.addWidget(first);
        root.addWidget(second);
        root.resize(640, 480);
        root.show();
        QTest::qWait(10);
        auto* seam = root.handle(1);
        const int x = origin(seam).x();
        const QPoint start(center(seam).x(), origin(seam).y() + 40);
        move(seam, start, Qt::NoButton);
        QTRY_COMPARE(pixel(seam, QPoint(0, 40)), highlight(seam));
        QVERIFY(pixel(seam, QPoint(0, seam->height() - 40)) != highlight(seam));
        auto* upper = dragSegment(seam, start, QPoint(30, 0));
        QVERIFY(upper);
        QCOMPARE(root.orientation(), Qt::Vertical);
        QCOMPARE(origin(upper).x(), x + 30);
        release(upper, start + QPoint(30, 0));
        QCOMPARE(origin(upper).x(), x + 30);
        QCOMPARE(origin(second->handle(1)).x(), x);
    }

    void releasingTheButtonOutsideEndsTheDrag()
    {
        Grid g;
        auto* handle = g.top->handle(1);
        const QPoint start = center(handle);
        press(handle, start);
        QCOMPARE(QWidget::mouseGrabber(), handle);
        move(handle, start + QPoint(10, 0), Qt::NoButton);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void shiftLineStopsAtBrokenRows()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {200, 440}, {320, 320}, {320, 320}});
        rowAt(root, 3)->handle(1)->setEnabled(false);
        QList<int> before;
        for (int i = 0; i < 4; ++i) before.append(origin(rowAt(root, i)->handle(1)).x());
        QCOMPARE(before[0], before[2]);
        QCOMPARE(before[0], before[3]);
        auto* third = rowAt(root, 2)->handle(1);
        move(third, center(third), Qt::NoButton, Qt::ShiftModifier);
        auto* first = rowAt(root, 0)->handle(1);
        const QPoint start = center(first);
        press(first, start, Qt::ShiftModifier);
        move(first, start + QPoint(-40, 0), Qt::LeftButton, Qt::ShiftModifier);
        release(first, start + QPoint(-40, 0), Qt::ShiftModifier);
        QCOMPARE(origin(first).x(), before[0] - 40);
        for (int i = 1; i < 4; ++i) QCOMPARE(origin(rowAt(root, i)->handle(1)).x(), before[i]);
    }

    void deletedPreviewTargetIsSkipped()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {320, 320}});
        auto* first = rowAt(root, 0)->handle(1);
        move(first, center(first), Qt::NoButton, Qt::ShiftModifier);
        QTRY_COMPARE(pixel(rowAt(root, 2)->handle(1), QPoint(0, 5)), highlight(first));
        delete rowAt(root, 2);
        move(first, center(first), Qt::NoButton);
        QTRY_VERIFY(pixel(rowAt(root, 1)->handle(1), QPoint(0, 5)) != highlight(first));
    }

    void hiddenLineMemberIsSkipped()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {320, 320}});
        auto* first = rowAt(root, 0)->handle(1);
        const int x = origin(first).x();
        const QPoint start = center(first);
        press(first, start, Qt::ShiftModifier);
        move(first, start + QPoint(-20, 0), Qt::LeftButton, Qt::ShiftModifier);
        rowAt(root, 2)->widget(1)->hide();
        QCoreApplication::processEvents();
        QVERIFY(!rowAt(root, 2)->handle(1)->isVisible());
        move(first, start + QPoint(-40, 0), Qt::LeftButton, Qt::ShiftModifier);
        release(first, start + QPoint(-40, 0), Qt::ShiftModifier);
        QCOMPARE(origin(first).x(), x - 40);
        QCOMPARE(origin(rowAt(root, 1)->handle(1)).x(), x - 40);
    }

    void deletedLineMemberIsSkipped()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {320, 320}});
        QPointer<CDockSplitter> last = rowAt(root, 2);
        connect(rowAt(root, 0), &QSplitter::splitterMoved, this, [&last] { delete last.data(); });
        auto* first = rowAt(root, 0)->handle(1);
        const int x = origin(first).x();
        const QPoint start = center(first);
        press(first, start, Qt::ShiftModifier);
        move(first, start + QPoint(-40, 0), Qt::LeftButton, Qt::ShiftModifier);
        release(first, start + QPoint(-40, 0), Qt::ShiftModifier);
        QVERIFY(!last);
        QCOMPARE(origin(rowAt(root, 1)->handle(1)).x(), x - 40);
    }

    void customHandlesNeverCross_data()
    {
        QTest::addColumn<bool>("customTop");
        QTest::newRow("top") << true;
        QTest::newRow("bottom") << false;
    }

    void customHandlesNeverCross()
    {
        QFETCH(bool, customTop);
        CDockSplitter root(Qt::Vertical);
        for (bool custom : {customTop, !customTop})
        {
            CDockSplitter* row = custom ? new PlainHandleSplitter(Qt::Horizontal) : new CDockSplitter(Qt::Horizontal);
            row->addWidget(panel());
            row->addWidget(panel());
            root.addWidget(row);
        }
        root.resize(640, 480);
        root.show();
        QTest::qWait(10);
        auto* seam = root.handle(1);
        const int y = origin(seam).y();
        const QPoint start(origin(seam).x() + 40, center(seam).y());
        press(seam, start);
        move(seam, start + QPoint(0, 20), Qt::LeftButton);
        QCoreApplication::processEvents();
        release(seam, start + QPoint(0, 20));
        QCOMPARE(root.orientation(), Qt::Vertical);
        QCOMPARE(origin(seam).y(), y + 20);
    }

    void outerSegmentOfThreeColumnsSplitsOnce()
    {
        CDockSplitter root(Qt::Vertical);
        auto *a = panel(), *b = panel(), *c = panel(), *d = panel(), *e = panel(), *f = panel();
        root.addWidget(split(Qt::Horizontal, {a, b, c}));
        root.addWidget(split(Qt::Horizontal, {d, e, f}));
        root.resize(660, 480);
        root.show();
        QTest::qWait(10);
        const int aHeight = a->height(), bHeight = b->height(), cHeight = c->height();
        const QPoint start(center(a).x(), center(root.handle(1)).y());
        auto* left = dragSegment(root.handle(1), start, QPoint(0, 25));
        QVERIFY(left);
        release(left, start + QPoint(0, 25));
        QCOMPARE(a->height(), aHeight + 25);
        QCOMPARE(b->height(), bHeight);
        QCOMPARE(c->height(), cHeight);
    }

    void otherButtonsAndStrayEventsFallThrough()
    {
        Grid g;
        auto* handle = g.top->handle(1);
        const QPoint start = center(handle);
        const int x = origin(handle).x();
        send(handle, QEvent::MouseButtonPress, start, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        send(handle, QEvent::MouseButtonRelease, start, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
        g.top->setOpaqueResize(false);
        release(handle, start + QPoint(30, 0));
        QCOMPARE(origin(handle).x(), x);
        g.top->setOpaqueResize(true);
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(handle, &enter);
        QTRY_COMPARE(pixel(handle, QPoint(0, 5)), highlight(handle));
        press(handle, start);
        move(handle, start + QPoint(20, 0), Qt::LeftButton);
        QEvent ungrab(QEvent::UngrabMouse);
        QApplication::sendEvent(handle, &ungrab);
        move(handle, start + QPoint(40, 0), Qt::LeftButton);
        release(handle, start + QPoint(40, 0));
        QCOMPARE(origin(handle).x(), x + 20);
    }

    void deletionDuringMoveIsSurvived_data()
    {
        QTest::addColumn<bool>("opaque");
        QTest::newRow("opaque") << true;
        QTest::newRow("rubber-band") << false;
    }

    void deletionDuringMoveIsSurvived()
    {
        QFETCH(bool, opaque);
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* top = split(Qt::Horizontal, {panel(), panel()});
        top->setOpaqueResize(opaque);
        QPointer<CDockSplitter> root = split(Qt::Vertical, {top, split(Qt::Horizontal, {panel(), panel()})});
        layout->addWidget(root);
        window.resize(640, 480);
        window.show();
        QTest::qWait(10);
        connect(top, &QSplitter::splitterMoved, this, [&root] { delete root.data(); });
        auto* handle = top->handle(1);
        const QPoint start = center(handle);
        press(handle, start);
        move(handle, start + QPoint(20, 0), Qt::LeftButton);
        if (root) release(handle, start + QPoint(20, 0));
        QVERIFY(!root);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void hidingDuringMoveEndsTheDrag()
    {
        Grid g;
        auto* handle = g.top->handle(1);
        connect(g.top, &QSplitter::splitterMoved, this, [&g] { g.root.hide(); });
        const QPoint start = center(handle);
        press(handle, start);
        move(handle, start + QPoint(20, 0), Qt::LeftButton);
        QVERIFY(g.root.isHidden());
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void oddHandleWidthsLandExactly_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("1") << 1;
        QTest::newRow("3") << 3;
    }

    void oddHandleWidthsLandExactly()
    {
        QFETCH(int, width);
        Grid g;
        g.top->setHandleWidth(width);
        g.bottom->setHandleWidth(width);
        g.root.setHandleWidth(width);
        QTest::qWait(10);
        auto* handle = g.top->handle(1);
        const int x = origin(handle).x();
        const QPoint start = center(handle);
        press(handle, start);
        move(handle, start + QPoint(17, 0), Qt::LeftButton);
        release(handle, start + QPoint(17, 0));
        QCOMPARE(origin(handle).x(), x + 17);
    }

    static void key(QWidget* target, QEvent::Type type, int code)
    {
        QKeyEvent event(type, code, type == QEvent::KeyPress ? Qt::ShiftModifier : Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    }

    void shiftKeyLightsTheLineWhileHovering()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {320, 320}});
        auto* first = rowAt(root, 0)->handle(1);
        auto* last = rowAt(root, 2)->handle(1);
        const QRgb lit = highlight(first);
        move(first, center(first), Qt::NoButton);
        QTRY_COMPARE(pixel(first, QPoint(0, 5)), lit);
        key(&root, QEvent::KeyPress, Qt::Key_A);
        QVERIFY(pixel(last, QPoint(0, 5)) != lit);
        key(&root, QEvent::KeyPress, Qt::Key_Shift);
        QCOMPARE(pixel(last, QPoint(0, 5)), lit);
        key(&root, QEvent::KeyRelease, Qt::Key_Shift);
        QTRY_VERIFY(pixel(last, QPoint(0, 5)) != lit);

        press(first, center(first));
        key(&root, QEvent::KeyPress, Qt::Key_Shift);
        QCOMPARE(pixel(last, QPoint(0, 5)), lit);
        key(&root, QEvent::KeyRelease, Qt::Key_Shift);
        release(first, center(first));

        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(first, &leave);
        key(&root, QEvent::KeyPress, Qt::Key_Shift);
        QTest::qWait(400);
        QVERIFY(pixel(last, QPoint(0, 5)) != lit);
    }

    void shiftKeyDuringRebuildIsIgnored()
    {
        Grid g;
        auto* seam = g.seam();
        const QPoint start = g.leftHalf();
        move(seam, start, Qt::NoButton);
        press(seam, start);
        move(seam, start + QPoint(15, 0), Qt::LeftButton);
        key(&g.root, QEvent::KeyPress, Qt::Key_Shift);
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Horizontal);
        release(g.top->handle(1), start + QPoint(15, 0));
    }

    void junctionStaysLitOnTheLine()
    {
        Grid g;
        auto* top = g.top->handle(1);
        auto* seam = g.seam();
        const QRgb lit = highlight(seam);
        const int jx = origin(top).x() - origin(seam).x();
        move(top, center(top), Qt::NoButton, Qt::ShiftModifier);
        QTRY_COMPARE(pixel(seam, QPoint(jx, 0)), lit);
        QVERIFY(pixel(seam, QPoint(jx - 20, 0)) != lit);
        const QPoint start = center(top);
        press(top, start, Qt::ShiftModifier);
        move(top, start + QPoint(-40, 0), Qt::LeftButton, Qt::ShiftModifier);
        QTRY_COMPARE(pixel(seam, QPoint(jx - 40, 0)), lit);
        QVERIFY(pixel(seam, QPoint(jx, 0)) != lit);
        release(top, start + QPoint(-40, 0), Qt::ShiftModifier);
        QTRY_VERIFY(pixel(seam, QPoint(jx - 40, 0)) != lit);
    }

    void crossingDragLightsTheJunction()
    {
        Grid g;
        auto* seam = g.seam();
        auto* top = g.top->handle(1);
        const QRgb lit = highlight(seam);
        const QPoint crossing(center(top).x(), center(seam).y());
        press(seam, crossing);
        move(seam, crossing + QPoint(20, 20), Qt::LeftButton);
        QTRY_COMPARE(pixel(seam, QPoint(origin(top).x() - origin(seam).x(), 0)), lit);
        release(seam, crossing + QPoint(20, 20));
    }


    void misalignedCrossingIsNotBridged()
    {
        Grid g;
        const int total = g.bottom->sizes()[0] + g.bottom->sizes()[1];
        g.bottom->setSizes({g.top->sizes()[0] + 4, total - g.top->sizes()[0] - 4});
        QTest::qWait(10);
        auto* seam = g.seam();
        auto* top = g.top->handle(1);
        QCOMPARE(origin(g.bottom->handle(1)).x(), origin(top).x() + 4);
        const QPoint crossing(center(top).x() + 2, center(seam).y());
        move(seam, crossing, Qt::NoButton);
        QTRY_COMPARE(pixel(top, QPoint(0, 5)), highlight(seam));
        QTRY_COMPARE(pixel(seam, QPoint(origin(top).x() - origin(seam).x(), 0)), highlight(seam));
    }

    void shiftKeyThenDragMovesTheLine_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("opaque");
        QTest::newRow("wizard") << 2 << true;
        QTest::newRow("rubber-band") << 2 << false;
        QTest::newRow("default") << -1 << true;
    }

    void shiftKeyThenDragMovesTheLine()
    {
        QFETCH(int, width);
        QFETCH(bool, opaque);
        Grid g;
        for (auto* s : {&g.root, static_cast<CDockSplitter*>(g.top), static_cast<CDockSplitter*>(g.bottom)})
        {
            if (width > 0) s->setHandleWidth(width);
            s->setOpaqueResize(opaque);
        }
        QTest::qWait(10);
        auto* top = g.top->handle(1);
        auto* bottom = g.bottom->handle(1);
        const int x = origin(top).x();
        const QPoint start = center(top);
        move(top, start, Qt::NoButton);
        key(&g.root, QEvent::KeyPress, Qt::Key_Shift);
        press(top, start, Qt::ShiftModifier);
        move(top, start + QPoint(-30, 0), Qt::LeftButton, Qt::ShiftModifier);
        release(top, start + QPoint(-30, 0), Qt::ShiftModifier);
        key(&g.root, QEvent::KeyRelease, Qt::Key_Shift);
        QCOMPARE(origin(top).x(), x - 30);
        QCOMPARE(origin(bottom).x(), x - 30);
    }

    void shiftDuringDragJoinsTheAlignedLine()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {200, 440}});
        auto* first = rowAt(root, 0)->handle(1);
        auto* second = rowAt(root, 1)->handle(1);
        auto* third = rowAt(root, 2)->handle(1);
        const int x = origin(first).x();
        const int other = origin(third).x();
        const QPoint start = center(first);
        press(first, start);
        move(first, start + QPoint(-20, 0), Qt::LeftButton);
        QCOMPARE(origin(first).x(), x - 20);
        QCOMPARE(origin(second).x(), x);
        move(first, start + QPoint(-40, 0), Qt::LeftButton, Qt::ShiftModifier);
        QCOMPARE(origin(first).x(), x - 40);
        QCOMPARE(origin(second).x(), x - 40);
        move(first, start + QPoint(-50, 0), Qt::LeftButton);
        QCOMPARE(origin(first).x(), x - 50);
        QCOMPARE(origin(second).x(), x);
        move(first, start + QPoint(-60, 0), Qt::LeftButton, Qt::ShiftModifier);
        QCOMPARE(origin(second).x(), x - 60);
        release(first, start + QPoint(-60, 0), Qt::ShiftModifier);
        QCOMPARE(origin(first).x(), x - 60);
        QCOMPARE(origin(second).x(), x - 60);
        QCOMPARE(origin(third).x(), other);
    }

    void shiftKeyDuringDragJoinsAtOnce()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}});
        auto* first = rowAt(root, 0)->handle(1);
        auto* second = rowAt(root, 1)->handle(1);
        const int x = origin(first).x();
        const QPoint start = center(first);
        press(first, start);
        move(first, start + QPoint(-20, 0), Qt::LeftButton);
        key(&root, QEvent::KeyPress, Qt::Key_Shift);
        QCOMPARE(origin(second).x(), x - 20);
        key(&root, QEvent::KeyRelease, Qt::Key_Shift);
        QCOMPARE(origin(second).x(), x);
        release(first, start + QPoint(-20, 0));
        QCOMPARE(origin(first).x(), x - 20);
        QCOMPARE(origin(second).x(), x);
    }

    void shiftDuringSegmentDragJoinsTheOtherSegment()
    {
        Grid g;
        const int seamY = origin(g.seam()).y();
        const QPoint start = g.leftHalf();
        auto* left = dragSegment(g.seam(), start, QPoint(0, 20));
        QVERIFY(left);
        QCOMPARE(origin(g.bottom->handle(1)).y(), seamY);
        move(left, start + QPoint(0, 30), Qt::LeftButton, Qt::ShiftModifier);
        release(left, start + QPoint(0, 30), Qt::ShiftModifier);
        QCOMPARE(origin(left).y(), seamY + 30);
        QCOMPARE(origin(g.bottom->handle(1)).y(), seamY + 30);
    }

    void shiftBeforeSegmentThresholdIsIgnored()
    {
        Grid g;
        auto* seam = g.seam();
        const QPoint start = g.leftHalf();
        move(seam, start, Qt::NoButton);
        press(seam, start);
        key(&g.root, QEvent::KeyPress, Qt::Key_Shift);
        key(&g.root, QEvent::KeyRelease, Qt::Key_Shift);
        release(seam, start);
        QCOMPARE(g.root.orientation(), Qt::Vertical);
    }

    void shiftAtReleaseDoesNotJoin()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}});
        auto* first = rowAt(root, 0)->handle(1);
        auto* second = rowAt(root, 1)->handle(1);
        const int x = origin(first).x();
        const QPoint start = center(first);
        press(first, start);
        move(first, start + QPoint(-20, 0), Qt::LeftButton);
        release(first, start + QPoint(-20, 0), Qt::ShiftModifier);
        QCOMPARE(origin(second).x(), x);
    }

    void deletedLineMemberIsNotJoined()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {320, 320}});
        auto* first = rowAt(root, 0)->handle(1);
        auto* second = rowAt(root, 1)->handle(1);
        const int x = origin(first).x();
        const QPoint start = center(first);
        press(first, start);
        move(first, start + QPoint(-20, 0), Qt::LeftButton);
        delete rowAt(root, 2);
        move(first, start + QPoint(-30, 0), Qt::LeftButton, Qt::ShiftModifier);
        release(first, start + QPoint(-30, 0), Qt::ShiftModifier);
        QCOMPARE(origin(second).x(), x - 30);
    }

    void shiftReleaseDropsTheLineFromARubberBand()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}});
        for (int i = 0; i < 2; ++i) rowAt(root, i)->setOpaqueResize(false);
        auto* first = rowAt(root, 0)->handle(1);
        auto* second = rowAt(root, 1)->handle(1);
        const int x = origin(first).x();
        const QPoint start = center(first);
        press(first, start, Qt::ShiftModifier);
        move(first, start + QPoint(-30, 0), Qt::LeftButton, Qt::ShiftModifier);
        move(first, start + QPoint(-30, 0), Qt::LeftButton);
        release(first, start + QPoint(-30, 0));
        QCOMPARE(origin(first).x(), x - 30);
        QCOMPARE(origin(second).x(), x);
    }

    void deletionDuringRevertIsSurvived_data()
    {
        QTest::addColumn<bool>("byKey");
        QTest::newRow("key") << true;
        QTest::newRow("move") << false;
    }

    void deletionDuringRevertIsSurvived()
    {
        QFETCH(bool, byKey);
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* top = split(Qt::Horizontal, {panel(), panel()});
        auto* bottom = split(Qt::Horizontal, {panel(), panel()});
        QPointer<CDockSplitter> root = split(Qt::Vertical, {top, bottom});
        layout->addWidget(root);
        window.resize(640, 480);
        window.show();
        QTest::qWait(10);
        auto* handle = top->handle(1);
        const QPoint start = center(handle);
        press(handle, start, Qt::ShiftModifier);
        move(handle, start + QPoint(-20, 0), Qt::LeftButton, Qt::ShiftModifier);
        connect(bottom, &QSplitter::splitterMoved, this, [&root] { delete root.data(); });
        if (byKey) key(top->widget(0), QEvent::KeyRelease, Qt::Key_Shift);
        else move(handle, start + QPoint(-25, 0), Qt::LeftButton);
        QVERIFY(!root);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void sameDirectionNeighbourIsHoisted_data()
    {
        QTest::addColumn<bool>("columnFirst");
        QTest::addColumn<int>("depth");
        QTest::newRow("right-side") << true << 1;
        QTest::newRow("left-side") << false << 1;
        QTest::newRow("right-side-nested") << true << 2;
        QTest::newRow("left-side-nested") << false << 2;
    }

    void sameDirectionNeighbourIsHoisted()
    {
        QFETCH(bool, columnFirst);
        QFETCH(int, depth);
        CDockSplitter root(Qt::Horizontal);
        auto *tl = panel(), *bl = panel(), *tr = panel(), *br = panel();
        QList<QWidget*> extras;
        QWidget* side = split(Qt::Vertical, {columnFirst ? tr : tl, columnFirst ? br : bl});
        for (int i = 0; i < depth; ++i)
        {
            auto* extra = panel();
            extra->setMaximumWidth(120);
            extras.append(extra);
            side = columnFirst ? split(Qt::Horizontal, {side, extra}) : split(Qt::Horizontal, {extra, side});
        }
        auto* plain = split(Qt::Vertical, {columnFirst ? tl : tr, columnFirst ? bl : br});
        root.addWidget(columnFirst ? static_cast<QWidget*>(plain) : side);
        root.addWidget(columnFirst ? side : static_cast<QWidget*>(plain));
        root.resize(1000, 480);
        root.show();
        QTest::qWait(10);
        QCOMPARE(origin(tl).y() + tl->height(), origin(tr).y() + tr->height());
        auto* seam = root.handle(1);
        const int seamX = origin(seam).x();
        const int tlWidth = tl->width(), blWidth = bl->width(), trWidth = tr->width(), brWidth = br->width();
        QList<int> extraWidths;
        for (auto* e : extras) extraWidths.append(e->width());
        const QPoint start(center(seam).x(), origin(seam).y() + 40);
        auto* upper = dragSegment(seam, start, QPoint(30, 0));
        QVERIFY(upper);
        release(upper, start + QPoint(30, 0));
        QCOMPARE(tl->width(), tlWidth + 30);
        QCOMPARE(tr->width(), trWidth - 30);
        QCOMPARE(bl->width(), blWidth);
        QCOMPARE(br->width(), brWidth);
        QCOMPARE(origin(bl).x() + bl->width() + root.handleWidth(), seamX + root.handleWidth());
        for (int i = 0; i < extras.size(); ++i) QCOMPARE(extras[i]->width(), extraWidths[i]);
    }

    void hoistKeepsClosedPanelsClosed()
    {
        CDockSplitter root(Qt::Horizontal);
        auto *tl = panel(), *bl = panel(), *tr = panel(), *br = panel(), *extra = panel(), *closed = panel();
        extra->setMaximumWidth(120);
        auto* side = split(Qt::Horizontal, {split(Qt::Vertical, {tr, br}), extra, closed});
        closed->hide();
        root.addWidget(split(Qt::Vertical, {tl, bl}));
        root.addWidget(side);
        root.resize(1000, 480);
        root.show();
        QTest::qWait(10);
        auto* seam = root.handle(1);
        const QPoint start(center(seam).x(), origin(seam).y() + 40);
        auto* upper = dragSegment(seam, start, QPoint(30, 0));
        QVERIFY(upper);
        release(upper, start + QPoint(30, 0));
        QVERIFY(closed->isHidden());
        QVERIFY(extra->isVisible());
        QCOMPARE(closed->parentWidget(), &root);
    }

    void sameDirectionWrapperIsLookedThrough()
    {
        CDockSplitter root(Qt::Horizontal);
        auto *tl = panel(), *bl = panel(), *tr = panel(), *br = panel(), *closed = panel();
        auto* wrapper = split(Qt::Horizontal, {split(Qt::Vertical, {tl, bl}), closed});
        closed->hide();
        root.addWidget(wrapper);
        root.addWidget(split(Qt::Vertical, {tr, br}));
        root.resize(1000, 480);
        root.show();
        QTest::qWait(10);
        const int tlWidth = tl->width(), blWidth = bl->width();
        auto* seam = root.handle(1);
        const QPoint start(center(seam).x(), origin(seam).y() + 40);
        auto* upper = dragSegment(seam, start, QPoint(30, 0));
        QVERIFY(upper);
        release(upper, start + QPoint(30, 0));
        QCOMPARE(tl->width(), tlWidth + 30);
        QCOMPARE(bl->width(), blWidth);
        QVERIFY(closed->isHidden());
        QCOMPARE(closed->parentWidget(), wrapper);
    }

    void rightToLeftRowsPickThePhysicalSegment()
    {
        Grid g;
        g.root.setLayoutDirection(Qt::RightToLeft);
        QTest::qWait(10);
        const int tlHeight = g.tl->height(), trHeight = g.tr->height();
        const QPoint start = g.leftHalf();
        auto* left = dragSegment(g.seam(), start, QPoint(0, 20));
        QVERIFY(left);
        release(left, start + QPoint(0, 20));
        QCOMPARE(g.tr->height(), trHeight + 20);
        QCOMPARE(g.tl->height(), tlHeight);
    }

    void releaseBeforeRebuildEndsTheDrag_data()
    {
        QTest::addColumn<bool>("opaque");
        QTest::newRow("opaque") << true;
        QTest::newRow("rubber-band") << false;
    }

    void releaseBeforeRebuildEndsTheDrag()
    {
        QFETCH(bool, opaque);
        Grid g;
        for (auto* s : {&g.root, g.top, g.bottom}) s->setOpaqueResize(opaque);
        const int seamY = origin(g.seam()).y();
        const QPoint start = g.leftHalf();
        press(g.seam(), start);
        move(g.seam(), start + QPoint(0, 20), Qt::LeftButton);
        release(g.seam(), start + QPoint(0, 30));
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Horizontal);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
        QCOMPARE(origin(g.top->handle(1)).y(), seamY + 30);
        QCOMPARE(origin(g.bottom->handle(1)).y(), seamY);
    }

    void deletionDuringRebuildIsSurvived_data()
    {
        QTest::addColumn<bool>("onRotation");
        QTest::newRow("rotation") << true;
        QTest::newRow("first-move") << false;
    }

    void deletionDuringRebuildIsSurvived()
    {
        QFETCH(bool, onRotation);
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* top = split(Qt::Horizontal, {panel(), panel()});
        auto* bottom = split(Qt::Horizontal, {panel(), panel()});
        QPointer<CDockSplitter> root = split(Qt::Vertical, {top, bottom});
        layout->addWidget(root);
        window.resize(640, 480);
        window.show();
        QTest::qWait(10);
        const QList<QSplitter*> watched = onRotation ? QList<QSplitter*>{root.data()} : QList<QSplitter*>{top, bottom};
        for (auto* s : watched)
            connect(s, &QSplitter::splitterMoved, this, [&root] { delete root.data(); });
        auto* seam = root->handle(1);
        const QPoint start(origin(seam).x() + 40, center(seam).y());
        press(seam, start);
        move(seam, start + QPoint(0, 20), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(!root);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void deletedSnapPartnerIsSkipped()
    {
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* top = split(Qt::Horizontal, {panel(), panel()});
        QPointer<CDockSplitter> bottom = split(Qt::Horizontal, {panel(), panel()});
        auto* root = split(Qt::Vertical, {top, bottom});
        layout->addWidget(root);
        window.resize(640, 480);
        window.show();
        QTest::qWait(10);
        top->setSizes({300, 300});
        bottom->setSizes({306, 294});
        QTest::qWait(10);
        connect(top, &QSplitter::splitterMoved, this, [&bottom] { delete bottom.data(); });
        auto* handle = top->handle(1);
        const int partner = origin(bottom->handle(1)).x();
        const QPoint start = center(handle);
        press(handle, start);
        move(handle, start + QPoint(2, 0), Qt::LeftButton);
        QVERIFY(!bottom);
        release(handle, start + QPoint(2, 0));
        QCOMPARE(origin(handle).x(), partner);
    }

    void hidingDuringShiftRevertEndsTheDrag()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{320, 320}, {320, 320}, {320, 320}});
        auto* handle = rowAt(root, 0)->handle(1);
        const QPoint start = center(handle);
        press(handle, start, Qt::ShiftModifier);
        move(handle, start + QPoint(-20, 0), Qt::LeftButton, Qt::ShiftModifier);
        const int last = origin(rowAt(root, 2)->handle(1)).x();
        connect(rowAt(root, 1), &QSplitter::splitterMoved, this, [&root] { root.hide(); });
        move(handle, start + QPoint(-25, 0), Qt::LeftButton);
        QVERIFY(root.isHidden());
        QCOMPARE(origin(rowAt(root, 2)->handle(1)).x(), last);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void clickDoesNotSnapARubberBand()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{300, 300}, {306, 294}});
        rowAt(root, 0)->setOpaqueResize(false);
        auto* handle = rowAt(root, 0)->handle(1);
        const int x = origin(handle).x();
        const QPoint start = center(handle);
        press(handle, start);
        release(handle, start);
        QCOMPARE(origin(handle).x(), x);
    }

    void rotationKeepsFocus()
    {
        CDockSplitter root(Qt::Vertical);
        auto* edit = new QLineEdit;
        edit->setMinimumSize(80, 70);
        auto* top = split(Qt::Horizontal, {edit, panel(), panel()});
        auto* bottom = split(Qt::Horizontal, {panel(), panel(), panel()});
        root.addWidget(top);
        root.addWidget(bottom);
        root.resize(700, 480);
        root.show();
        QTest::qWait(10);
        const int topTotal = top->sizes()[0] + top->sizes()[1] + top->sizes()[2];
        top->setSizes({200, 200, topTotal - 400});
        const int bottomTotal = bottom->sizes()[0] + bottom->sizes()[1] + bottom->sizes()[2];
        const int x = top->handle(2)->x();
        bottom->setSizes({x, 140, bottomTotal - x - 140});
        QTest::qWait(10);
        edit->setFocus();
        QCOMPARE(root.focusWidget(), edit);
        const QPoint start(origin(root.handle(1)).x() + 40, center(root.handle(1)).y());
        auto* left = dragSegment(root.handle(1), start, QPoint(0, 20));
        QVERIFY(left);
        release(left, start + QPoint(0, 20));
        QVERIFY(qobject_cast<CDockSplitter*>(top->widget(0)));
        QCOMPARE(root.focusWidget(), edit);
    }

    void lineClampKeepsNarrowHandlesAligned_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("mirrored");
        QTest::addColumn<bool>("columns");
        for (const int width : {1, 2, 3, 4})
        {
            QTest::addRow("%d", width) << width << false << false;
            QTest::addRow("%d-rtl", width) << width << true << false;
            QTest::addRow("%d-columns", width) << width << false << true;
        }
    }

    void lineClampKeepsNarrowHandlesAligned()
    {
        QFETCH(int, width);
        QFETCH(bool, mirrored);
        QFETCH(bool, columns);
        const Qt::Orientation inner = columns ? Qt::Vertical : Qt::Horizontal;
        CDockSplitter root(columns ? Qt::Horizontal : Qt::Vertical);
        if (mirrored) root.setLayoutDirection(Qt::RightToLeft);
        const QList<CDockSplitter*> rows{split(inner, {panel(), panel()}),
                                         split(inner, {panel(), columns ? panel(80, 220) : panel(300)})};
        for (auto* r : rows) root.addWidget(r);
        for (auto* r : rows) r->setHandleWidth(width);
        root.setHandleWidth(width);
        root.resize(640, columns ? 400 : 480);
        root.show();
        for (auto* r : rows) r->setSizes(columns ? QList<int>{150, 250} : QList<int>{320, 320});
        QTest::qWait(10);
        auto* handle = rows[0]->handle(1);
        const QPoint start = center(handle);
        auto at = [inner](const QWidget* w) { return inner == Qt::Horizontal ? origin(w).x() : origin(w).y(); };
        for (const int d : {-300, 300})
        {
            const QPoint delta = inner == Qt::Horizontal ? QPoint(d, 0) : QPoint(0, d);
            press(handle, center(handle), Qt::ShiftModifier);
            move(handle, start + delta, Qt::LeftButton, Qt::ShiftModifier);
            release(handle, start + delta, Qt::ShiftModifier);
            QCOMPARE(at(rows[0]->handle(1)), at(rows[1]->handle(1)));
        }
    }

    void rebuildIsDroppedWhenTheDragEnds_data()
    {
        QTest::addColumn<int>("type");
        QTest::newRow("ungrab") << int(QEvent::UngrabMouse);
        QTest::newRow("deactivate") << int(QEvent::WindowDeactivate);
    }

    void rebuildIsDroppedWhenTheDragEnds()
    {
        QFETCH(int, type);
        Grid g;
        const QPoint start = g.leftHalf();
        press(g.seam(), start);
        move(g.seam(), start + QPoint(0, 20), Qt::LeftButton);
        QEvent end(static_cast<QEvent::Type>(type));
        QApplication::sendEvent(g.seam(), &end);
        QCoreApplication::processEvents();
        QCOMPARE(g.root.orientation(), Qt::Vertical);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void rebuildIsDroppedWhenTheRowIsRemoved()
    {
        Grid g;
        const QPoint start = g.leftHalf();
        press(g.seam(), start);
        move(g.seam(), start + QPoint(0, 20), Qt::LeftButton);
        delete g.top;
        QCoreApplication::processEvents();
        QCOMPARE(g.root.count(), 1);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void rotationReportsAMove()
    {
        Grid g;
        int moves = 0;
        connect(&g.root, &QSplitter::splitterMoved, this, [&moves] { ++moves; });
        const QPoint start = g.leftHalf();
        auto* left = dragSegment(g.seam(), start, QPoint(0, 20));
        QVERIFY(left);
        QCOMPARE(moves, 1);
        release(left, start + QPoint(0, 20));
    }

    void unreachableSnapPartnerStaysDark()
    {
        CDockSplitter root(Qt::Vertical);
        showRows(root, {{300, 300}, {306, 294}});
        auto* top = rowAt(root, 0);
        top->widget(1)->setMinimumWidth(top->widget(1)->width() - 2);
        auto* handle = top->handle(1);
        auto* partner = rowAt(root, 1)->handle(1);
        const int x = origin(handle).x();
        const QPoint start = center(handle);
        press(handle, start);
        move(handle, start + QPoint(3, 0), Qt::LeftButton);
        QCOMPARE(origin(handle).x(), x + 2);
        QVERIFY(pixel(partner, QPoint(0, 1)) != highlight(partner));
        release(handle, start + QPoint(3, 0));
    }

    void nestedRowDividerCrossesTheSeam_data()
    {
        QTest::addColumn<bool>("nestedAbove");
        QTest::newRow("above") << true;
        QTest::newRow("below") << false;
    }

    void nestedRowDividerCrossesTheSeam()
    {
        QFETCH(bool, nestedAbove);
        CDockSplitter root(Qt::Vertical);
        auto *left = panel(), *mid = panel(), *other = panel();
        auto *farLeft = panel(), *farMid = panel(), *farRight = panel();
        auto* nested = split(Qt::Horizontal, {left, mid});
        auto* near = split(Qt::Horizontal, {nested, other});
        auto* far = split(Qt::Horizontal, {farLeft, farMid, farRight});
        root.addWidget(nestedAbove ? near : far);
        root.addWidget(nestedAbove ? far : near);
        root.resize(700, 480);
        root.show();
        QTest::qWait(10);
        const int hw = near->handleWidth();
        near->setSizes({300 + hw, near->width() - 300 - 2 * hw});
        nested->setSizes({150, 150});
        far->setSizes({150, 400, far->width() - 550 - 2 * hw});
        QTest::qWait(10);
        QCOMPARE(origin(nested->handle(1)).x(), origin(far->handle(1)).x());
        QVERIFY(qAbs(origin(near->handle(1)).x() - origin(far->handle(2)).x()) > 2);
        const int leftHeight = left->height(), midHeight = mid->height();
        const int farLeftHeight = farLeft->height(), farMidHeight = farMid->height();
        auto* seam = root.handle(1);
        const QPoint start(origin(seam).x() + 40, center(seam).y());
        auto* moved = dragSegment(seam, start, QPoint(0, 20));
        QVERIFY(moved);
        release(moved, start + QPoint(0, 20));
        QCOMPARE(left->height(), leftHeight + (nestedAbove ? 20 : -20));
        QCOMPARE(farLeft->height(), farLeftHeight + (nestedAbove ? -20 : 20));
        QCOMPARE(mid->height(), midHeight);
        QCOMPARE(farMid->height(), farMidHeight);
        QVERIFY(!left->parentWidget()->isAncestorOf(mid));
    }

    void hidingDuringRotationReportCancelsTheDrag()
    {
        Grid g;
        connect(&g.root, &QSplitter::splitterMoved, this, [&g] { g.root.hide(); });
        const QPoint start = g.leftHalf();
        press(g.seam(), start);
        move(g.seam(), start + QPoint(0, 20), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(g.root.isHidden());
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void releaseModifiersSurviveTheRebuild()
    {
        Grid g;
        const int seamY = origin(g.seam()).y();
        const QPoint start = g.leftHalf();
        press(g.seam(), start);
        move(g.seam(), start + QPoint(0, 20), Qt::LeftButton);
        release(g.seam(), start + QPoint(0, 6), Qt::ControlModifier);
        QCoreApplication::processEvents();
        QCOMPARE(origin(g.top->handle(1)).y(), seamY + 6);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
    }

    void flattenedCrossingIntoCustomHandlesDragsWhole()
    {
        CDockSplitter root(Qt::Vertical);
        auto *left = panel(), *mid = panel(), *other = panel();
        auto* nested = split(Qt::Horizontal, {left, mid});
        auto* near = new PlainHandleSplitter(Qt::Horizontal);
        near->setChildrenCollapsible(false);
        near->addWidget(nested);
        near->addWidget(other);
        auto* far = split(Qt::Horizontal, {panel(), panel(), panel()});
        root.addWidget(near);
        root.addWidget(far);
        root.resize(700, 480);
        root.show();
        QTest::qWait(10);
        const int hw = near->handleWidth();
        near->setSizes({300 + hw, near->width() - 300 - 2 * hw});
        nested->setSizes({150, 150});
        far->setSizes({150, 400, far->width() - 550 - 2 * hw});
        root.setUpdatesEnabled(false);
        QTest::qWait(10);
        QCOMPARE(origin(nested->handle(1)).x(), origin(far->handle(1)).x());
        auto* seam = root.handle(1);
        const int y = origin(seam).y();
        const QPoint start(origin(seam).x() + 40, center(seam).y());
        auto* moved = dragSegment(seam, start, QPoint(0, 20));
        QCOMPARE(moved, seam);
        release(moved, start + QPoint(0, 20));
        QCOMPARE(origin(seam).y(), y + 20);
        QCOMPARE(QWidget::mouseGrabber(), nullptr);
        QVERIFY(!root.updatesEnabled());
    }
};

QTEST_MAIN(SeamSegmentTest)
#include "SeamSegmentTest.moc"
