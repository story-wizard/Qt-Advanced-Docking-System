/*******************************************************************************
** Qt Advanced Docking System
** Copyright (C) 2017 Uwe Kindler
** 
** This library is free software; you can redistribute it and/or
** modify it under the terms of the GNU Lesser General Public
** License as published by the Free Software Foundation; either
** version 2.1 of the License, or (at your option) any later version.
** 
** This library is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
** Lesser General Public License for more details.
** 
** You should have received a copy of the GNU Lesser General Public
** License along with this library; If not, see <http://www.gnu.org/licenses/>.
******************************************************************************/


//============================================================================
/// \file   DockSplitter.cpp
/// \author Uwe Kindler
/// \date   24.03.2017
/// \brief  Implementation of CDockSplitter
//============================================================================

//============================================================================
//                                   INCLUDES
//============================================================================
#include "DockSplitter.h"

#include <QApplication>
#include <functional>
#include <QDebug>
#include <QChildEvent>
#include <QCursor>
#include <QElapsedTimer>
#include <QHash>
#include <QVariant>
#include <QMouseEvent>
#include <QPointer>
#include <QPainter>
#include <QVariantAnimation>
#include <QTimer>
#include <QSplitterHandle>
#include "DockAreaWidget.h"
#include "DockWidget.h"
#include "DockManager.h"

namespace ads
{
namespace
{
// PROTOTYPE (seam segments): throwaway, see branch prototype/seam-segments.
constexpr int kAlignTolerance = 2;
constexpr int kSnapDistance = 10;

int across(Qt::Orientation o, const QPoint& p) { return o == Qt::Horizontal ? p.x() : p.y(); }
int along(Qt::Orientation o, const QPoint& p) { return o == Qt::Horizontal ? p.y() : p.x(); }
QPoint acrossPoint(Qt::Orientation o, int v) { return o == Qt::Horizontal ? QPoint(v, 0) : QPoint(0, v); }

int centerAcross(const QSplitterHandle* h)
{
    return across(h->orientation(), h->mapToGlobal(h->rect().center()));
}

CDockSplitter* makeDockSplitter(Qt::Orientation o)
{
    auto* s = new CDockSplitter(o);
    s->setOpaqueResize(CDockManager::testConfigFlag(CDockManager::OpaqueSplitterResize));
    s->setChildrenCollapsible(false);
    return s;
}

int handleIndex(const QSplitter* s, const QSplitterHandle* h)
{
    for (int i = 1; i < s->count(); ++i)
        if (s->handle(i) == h) return i;
    return -1;
}

QSplitter* effectiveSplitter(QWidget* w)
{
    auto* s = qobject_cast<CDockSplitter*>(w);
    while (s)
    {
        QWidget* only = nullptr;
        int visible = 0;
        for (int i = 0; i < s->count(); ++i)
            if (!s->widget(i)->isHidden())
            {
                ++visible;
                only = s->widget(i);
            }
        if (visible != 1) return s;
        auto* next = qobject_cast<CDockSplitter*>(only);
        if (!next) return s;
        s = next;
    }
    return nullptr;
}

void dumpTree(QWidget* w, int depth)
{
    const QRect g(w->mapToGlobal(QPoint()), w->size());
    QString line = QString(depth * 2, QLatin1Char(' ')) + QString::fromLatin1(w->metaObject()->className())
        + QStringLiteral(" vis=%1 hid=%2 g=%3,%4 %5x%6").arg(w->isVisible()).arg(w->isHidden())
            .arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height());
    auto* s = qobject_cast<QSplitter*>(w);
    if (s)
    {
        line += QStringLiteral(" %1").arg(s->orientation() == Qt::Horizontal ? "H" : "V");
        for (int i = 1; i < s->count(); ++i)
        {
            const QPoint hp = s->handle(i)->mapToGlobal(QPoint());
            line += QStringLiteral(" h%1:%2,%3%4").arg(i).arg(hp.x()).arg(hp.y()).arg(s->handle(i)->isVisible() ? "" : "(hidden)");
        }
    }
    if (auto* area = qobject_cast<CDockAreaWidget*>(w))
        if (auto* dw = area->currentDockWidget()) line += QStringLiteral(" [%1]").arg(dw->windowTitle());
    qInfo().noquote() << "SEAMTREE" << line;
    if (s)
        for (int i = 0; i < s->count(); ++i) dumpTree(s->widget(i), depth + 1);
}
}

class DockSplitterHandle : public QSplitterHandle
{
    struct Target
    {
        QPointer<DockSplitterHandle> handle;
        int start = 0;
    };
    struct Crossing
    {
        int along = 0;
        int a = 0;
        int b = 0;
    };
    QList<Target> targets;
    bool intersectionActive = false;
    bool intersectionHovered = false;
    bool pointerHovered = false;
    bool pressed = false;
    bool pendingSegment = false;
    bool rebuilding = false;
    QPoint pressGlobal;
    QRect hoverSpan;
    QVariantAnimation highlightAnimation;
    QTimer highlightDelay;
    qreal highlightOpacity = 0.0;
    bool highlightVisible = false;

    void updateHighlight()
    {
        const bool visible = intersectionActive || intersectionHovered || pointerHovered || pressed;
        if (visible == highlightVisible) return;
        highlightVisible = visible;
        highlightDelay.stop();
        if (visible && highlightOpacity <= 0.0)
        {
            highlightDelay.start();
            return;
        }
        animateHighlight();
    }

    void animateHighlight()
    {
        highlightAnimation.stop();
        highlightAnimation.setStartValue(highlightOpacity);
        highlightAnimation.setEndValue(highlightVisible ? 1.0 : 0.0);
        highlightAnimation.start();
    }
    QList<QPointer<DockSplitterHandle>> previewTargets;

    void setPreview(const QList<DockSplitterHandle*>& handles)
    {
        QList<QPointer<DockSplitterHandle>> next;
        for (auto* handle : handles) next.append(handle);
        for (const auto& handle : previewTargets)
            if (handle && !next.contains(handle))
            {
                handle->intersectionHovered = false;
                handle->updateHighlight();
                handle->update();
            }
        previewTargets = next;
        for (const auto& handle : previewTargets)
            if (handle)
            {
                handle->intersectionHovered = true;
                handle->updateHighlight();
                handle->update();
            }
    }

    void clearTargets()
    {
        const auto previous = targets;
        targets.clear();
        for (const auto& target : previous)
            if (auto* h = target.handle.data())
            {
                static_cast<CDockSplitter*>(h->splitter())->setRubberBand(-1);
                h->intersectionActive = false;
                h->updateHighlight();
            }
    }

    QList<DockSplitterHandle*> allHandles() const
    {
        auto* root = splitter();
        while (auto* parent = qobject_cast<CDockSplitter*>(root->parentWidget()))
            root = parent;
        QList<DockSplitterHandle*> result;
        QList<CDockSplitter*> splitters{static_cast<CDockSplitter*>(root)};
        for (int n = 0; n < splitters.size(); ++n)
            for (int i = 0; i < splitters[n]->count(); ++i)
                if (auto* child = qobject_cast<CDockSplitter*>(splitters[n]->widget(i)))
                    splitters.append(child);
        for (auto* s : splitters)
            for (int i = 1; i < s->count(); ++i)
            {
                auto* h = dynamic_cast<DockSplitterHandle*>(s->handle(i));
                if (h && h->isVisible() && h->isEnabled()) result.append(h);
            }
        return result;
    }

    QList<DockSplitterHandle*> nearby(const QPoint& global) const
    {
        QList<DockSplitterHandle*> result;
        bool horizontal = false, vertical = false;
        const int margin = qMax(6, splitter()->handleWidth() + 1);
        for (auto* h : allHandles())
        {
            const QRect bounds(h->mapToGlobal(QPoint()), h->size());
            if (!bounds.adjusted(-margin, -margin, margin, margin).contains(global)) continue;
            result.append(h);
            horizontal |= h->orientation() == Qt::Horizontal;
            vertical |= h->orientation() == Qt::Vertical;
        }
        return horizontal && vertical ? result : QList<DockSplitterHandle*>();
    }

    QPair<int, int> alongExtent() const
    {
        const QRect g(mapToGlobal(QPoint()), size());
        return orientation() == Qt::Horizontal ? qMakePair(g.top(), g.bottom()) : qMakePair(g.left(), g.right());
    }

    QList<DockSplitterHandle*> lineHandles() const
    {
        QList<DockSplitterHandle*> candidates;
        const int mine = centerAcross(this);
        for (auto* h : allHandles())
            if (h != this && h->orientation() == orientation()
                && qAbs(centerAcross(h) - mine) <= kAlignTolerance)
                candidates.append(h);
        QList<DockSplitterHandle*> result{const_cast<DockSplitterHandle*>(this)};
        auto [lo, hi] = alongExtent();
        const int gap = splitter()->handleWidth() + 2;
        for (bool grew = true; grew;)
        {
            grew = false;
            for (auto* h : candidates)
            {
                if (result.contains(h)) continue;
                const auto [clo, chi] = h->alongExtent();
                if (clo > hi + gap || chi < lo - gap) continue;
                result.append(h);
                lo = qMin(lo, clo);
                hi = qMax(hi, chi);
                grew = true;
            }
        }
        return result;
    }

    QList<DockSplitterHandle*> collinearNeighbors() const
    {
        QList<DockSplitterHandle*> result;
        const auto [lo, hi] = alongExtent();
        const int gap = splitter()->handleWidth() + 2;
        for (auto* h : allHandles())
        {
            if (h == this || h->orientation() != orientation()) continue;
            const auto [clo, chi] = h->alongExtent();
            if (qAbs(clo - hi) <= gap || qAbs(chi - lo) <= gap) result.append(h);
        }
        return result;
    }

    QList<Crossing> crossings() const
    {
        auto* s = splitter();
        const int j = handleIndex(s, this);
        if (j < 1 || s->widget(j - 1)->isHidden()) return {};
        auto* a = effectiveSplitter(s->widget(j - 1));
        auto* b = effectiveSplitter(s->widget(j));
        if (!a || !b || a->orientation() == s->orientation() || b->orientation() == s->orientation())
            return {};
        QList<Crossing> result;
        for (int k = 1; k < a->count(); ++k)
        {
            auto* ha = a->handle(k);
            if (!ha->isVisible()) continue;
            const int ca = centerAcross(ha);
            for (int m = 1; m < b->count(); ++m)
            {
                auto* hb = b->handle(m);
                if (hb->isVisible() && qAbs(centerAcross(hb) - ca) <= kAlignTolerance)
                    result.append({ca, k, m});
            }
        }
        return result;
    }

    QRect segmentSpan(const QPoint& global) const
    {
        const auto cs = crossings();
        if (cs.isEmpty()) return {};
        const int t = along(orientation(), global);
        auto [lo, hi] = alongExtent();
        for (const auto& c : cs)
        {
            if (c.along < t) lo = qMax(lo, c.along);
            else hi = qMin(hi, c.along);
        }
        const QPoint origin = mapToGlobal(QPoint());
        return orientation() == Qt::Horizontal
            ? QRect(0, lo - origin.y(), width(), hi - lo + 1)
            : QRect(lo - origin.x(), 0, hi - lo + 1, height());
    }

    static DockSplitterHandle* splitAt(QSplitter* s, int j, const Crossing& c, int t)
    {
        QWidget* aOuter = s->widget(j - 1);
        QWidget* bOuter = s->widget(j);
        auto* a = effectiveSplitter(aOuter);
        auto* b = effectiveSplitter(bOuter);
        const Qt::Orientation o = s->orientation();
        const Qt::Orientation p = a->orientation();
        const int hw = s->handleWidth();
        const QList<int> sSizes = s->sizes();
        const int seamAt = across(o, s->handle(j)->mapToGlobal(QPoint()));
        const int crossAt = across(p, a->handle(c.a)->mapToGlobal(QPoint()));
        QHash<QWidget*, bool> hidden;
        QList<QWidget*> created;
        auto take = [&](QSplitter* x, int from, int to, QList<int>* sizes) {
            const QList<int> all = x->sizes();
            QList<QWidget*> r;
            for (int i = from; i < to; ++i)
            {
                r.append(x->widget(i));
                if (sizes) sizes->append(all[i]);
                hidden.insert(x->widget(i), x->widget(i)->isHidden());
            }
            return r;
        };
        auto extent = [&](const QList<QWidget*>& ws, const QList<int>& sizes) {
            int sum = 0, visible = 0;
            for (int i = 0; i < ws.size(); ++i)
                if (!hidden.value(ws[i]))
                {
                    sum += sizes[i];
                    ++visible;
                }
            return sum + qMax(0, visible - 1) * hw;
        };
        auto wrap = [&](const QList<QWidget*>& ws, const QList<int>& sizes) -> QWidget* {
            if (ws.size() == 1) return ws.first();
            auto* w = makeDockSplitter(p);
            for (auto* x : ws) w->addWidget(x);
            w->setSizes(sizes);
            created.append(w);
            return w;
        };
        QList<int> alSizes, arSizes, blSizes, brSizes;
        const auto al = take(a, 0, c.a, &alSizes);
        const auto ar = take(a, c.a, a->count(), &arSizes);
        const auto bl = take(b, 0, c.b, &blSizes);
        const auto br = take(b, c.b, b->count(), &brSizes);
        const QList<int> pSizes{extent(al, alSizes), extent(ar, arSizes)};
        QWidget* movedAR = wrap(ar, arSizes);
        QWidget* movedBL = wrap(bl, blSizes);
        if (al.size() > 1) a->insertWidget(0, wrap(al, alSizes));
        if (br.size() > 1) b->insertWidget(0, wrap(br, brSizes));
        a->setOrientation(o);
        b->setOrientation(o);
        a->addWidget(movedBL);
        b->insertWidget(0, movedAR);
        const QList<int> lrSizes{sSizes[j - 1], sSizes[j]};
        if (s->count() == 2)
        {
            s->setOrientation(p);
            s->setSizes(pSizes);
        }
        else
        {
            QHash<QWidget*, int> before;
            for (int i = 0; i < s->count(); ++i) before.insert(s->widget(i), sSizes[i]);
            auto* host = makeDockSplitter(p);
            created.append(host);
            hidden.insert(aOuter, false);
            hidden.insert(bOuter, false);
            host->addWidget(aOuter);
            host->addWidget(bOuter);
            s->insertWidget(j - 1, host);
            before.insert(host, sSizes[j - 1] + hw + sSizes[j]);
            QList<int> next;
            for (int i = 0; i < s->count(); ++i) next.append(before.value(s->widget(i)));
            s->setSizes(next);
            host->setSizes(pSizes);
        }
        a->setSizes(lrSizes);
        b->setSizes(lrSizes);
        for (int i = created.size() - 1; i >= 0; --i) created[i]->show();
        for (auto it = hidden.cbegin(); it != hidden.cend(); ++it) it.key()->setVisible(!it.value());
        auto place = [](QSplitter* x, int index, Qt::Orientation axis, int global) {
            if (!x || index < 1 || index >= x->count()) return;
            Q_UNUSED(axis);
            static_cast<DockSplitterHandle*>(x->handle(index))->moveToGlobal(global);
        };
        QSplitter* host = qobject_cast<QSplitter*>(aOuter->parentWidget());
        if (host) place(host, host->indexOf(aOuter) + 1, p, crossAt);
        place(a, 1, o, seamAt);
        place(b, 1, o, seamAt);
        qInfo().noquote() << "SEAMPROTO placed seam" << seamAt << "->" << across(o, a->handle(1)->mapToGlobal(QPoint()))
                          << across(o, b->handle(1)->mapToGlobal(QPoint())) << "cross" << crossAt;
        return static_cast<DockSplitterHandle*>((t < c.along ? a : b)->handle(1));
    }

    void startSegmentRebuild()
    {
        QPointer<QSplitter> s = splitter();
        const int j = handleIndex(s, this);
        const int offset = across(orientation(), pressGlobal) - across(orientation(), mapToGlobal(QPoint()));
        const int t = along(orientation(), pressGlobal);
        const QPoint press = pressGlobal;
        rebuilding = true;
        pressed = false;
        updateHighlight();
        if (mouseGrabber() == this) releaseMouse();
        QPointer<DockSplitterHandle> self(this);
        QTimer::singleShot(0, s, [self, s, j, offset, t, press] {
            if (self) self->rebuilding = false;
            if (!s || j < 1 || j >= s->count()) return;
            auto* cur = dynamic_cast<DockSplitterHandle*>(s->handle(j));
            if (!cur) return;
            QWidget* window = s->window();
            window->setUpdatesEnabled(false);
            QElapsedTimer timer;
            timer.start();
            for (int guard = 0; guard < 16; ++guard)
            {
                const auto cs = cur->crossings();
                if (cs.isEmpty()) break;
                cur = splitAt(cur->splitter(), handleIndex(cur->splitter(), cur), cs.first(), t);
            }
            qInfo().noquote() << "SEAMPROTO rebuild ms=" << timer.nsecsElapsed() / 1e6;
            window->setUpdatesEnabled(true);
            cur->beginSegmentDrag(press, offset);
        });
    }

    void beginSegmentDrag(const QPoint& press, int offset)
    {
        pressGlobal = press;
        pressed = true;
        hoverSpan = {};
        targets = {{this, across(orientation(), press) - offset}};
        updateHighlight();
        grabMouse();
        moveTargets(QCursor::pos(), false);
    }

    void beginTargets(const QList<DockSplitterHandle*>& handles)
    {
        for (auto* h : handles)
        {
            targets.append({h, across(h->orientation(), h->mapToGlobal(QPoint()))});
            h->intersectionActive = true;
            h->updateHighlight();
        }
    }

    void moveToGlobal(int global)
    {
        const Qt::Orientation o = orientation();
        QPointer<DockSplitterHandle> guard(this);
        const int pos = across(o, splitter()->mapFromGlobal(acrossPoint(o, global)));
        moveSplitter(pos);
        if (!guard) return;
        const int error = global - across(o, mapToGlobal(QPoint()));
        if (error != 0) moveSplitter(pos + error);
    }

    bool moveTargets(const QPoint& global, bool commit)
    {
        const auto activeTargets = targets;
        QPointer<DockSplitterHandle> guard(this);
        const bool snap = !(QGuiApplication::keyboardModifiers() & Qt::ControlModifier);
        QList<DockSplitterHandle*> snapped;
        for (const Qt::Orientation o : {Qt::Horizontal, Qt::Vertical})
        {
            int want = across(o, global) - across(o, pressGlobal);
            QList<Target> group;
            QList<DockSplitterHandle*> moving;
            for (const auto& target : activeTargets)
            {
                auto* h = target.handle.data();
                if (!h || !h->isVisible() || h->orientation() != o) continue;
                group.append(target);
                moving.append(h);
            }
            if (snap)
            {
                int best = kSnapDistance + 1;
                DockSplitterHandle* partner = nullptr;
                int snappedWant = want;
                for (const auto& target : group)
                    for (auto* q : target.handle->collinearNeighbors())
                    {
                        if (moving.contains(q)) continue;
                        const int d = across(o, q->mapToGlobal(QPoint())) - (target.start + want);
                        if (qAbs(d) < best)
                        {
                            best = qAbs(d);
                            partner = q;
                            snappedWant = want + d;
                        }
                    }
                if (partner)
                {
                    want = snappedWant;
                    snapped.append(partner);
                }
            }
            int allowed = want;
            for (const auto& target : group)
            {
                auto* h = target.handle.data();
                const int pos = across(o, h->splitter()->mapFromGlobal(acrossPoint(o, target.start + want)));
                const int legal = h->closestLegalPosition(pos) - pos + want;
                allowed = want > 0 ? qMin(allowed, legal) : qMax(allowed, legal);
            }
            for (const auto& target : group)
            {
                auto* h = target.handle.data();
                if (!h || (commit && h->opaqueResize())) continue;
                const int pos = across(o, h->splitter()->mapFromGlobal(acrossPoint(o, target.start + allowed)));
                if (commit || h->opaqueResize()) h->moveToGlobal(target.start + allowed);
                else static_cast<CDockSplitter*>(h->splitter())->setRubberBand(h->closestLegalPosition(pos));
                if (!guard) return false;
                if (targets.isEmpty()) return true;
            }
        }
        setPreview(snapped);
        return true;
    }

    void finish()
    {
        pressed = false;
        pendingSegment = false;
        clearTargets();
        setPreview({});
        updateHighlight();
        if (mouseGrabber() == this) releaseMouse();
        setCursor(orientation() == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor);
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QSplitterHandle::paintEvent(event);
        if (highlightOpacity > 0.0)
        {
            QPainter painter(this);
            painter.setOpacity(highlightOpacity);
            const bool whole = intersectionActive || intersectionHovered || !hoverSpan.isValid();
            painter.fillRect(whole ? rect() : hoverSpan, palette().color(QPalette::Active, QPalette::Highlight));
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (rebuilding) { event->accept(); return; }
        if (event->button() == Qt::LeftButton)
        {
            pressed = true;
            updateHighlight();
            pressGlobal = internal::globalPositionOf(event);
            auto handles = nearby(pressGlobal);
            const bool crossing = !handles.isEmpty();
            setPreview({});
            if (!crossing && (event->modifiers() & Qt::ShiftModifier)) handles = lineHandles();
            if (handles.size() > 1)
            {
                beginTargets(handles);
                setCursor(crossing ? Qt::SizeAllCursor
                                   : (orientation() == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor));
                grabMouse();
                event->accept();
                return;
            }
            {
                auto* s = splitter();
                const int j = handleIndex(s, this);
                auto describe = [](QWidget* w) {
                    QString d = QString::fromLatin1(w ? w->metaObject()->className() : "null");
                    if (auto* x = qobject_cast<QSplitter*>(w))
                    {
                        d += QStringLiteral(" %1 n=%2 [").arg(x->orientation() == Qt::Horizontal ? "H" : "V").arg(x->count());
                        for (int i = 1; i < x->count(); ++i)
                            d += QStringLiteral(" h%1:%2%3").arg(i).arg(centerAcross(x->handle(i))).arg(x->handle(i)->isVisible() ? "" : "(hidden)");
                        d += QStringLiteral(" ]");
                    }
                    return d;
                };
                qInfo().noquote() << "SEAMPROTO press" << (orientation() == Qt::Horizontal ? "H" : "V")
                    << "j=" << j << "count=" << s->count() << "parent=" << describe(s->parentWidget())
                    << "| A=" << (j > 0 ? describe(s->widget(j - 1)) : QString())
                    << "| B=" << (j >= 0 ? describe(s->widget(j)) : QString())
                    << "| crossings=" << crossings().size();
                QWidget* root = s;
                while (qobject_cast<CDockSplitter*>(root->parentWidget())) root = root->parentWidget();
                dumpTree(root, 0);
            }
            if (!crossings().isEmpty())
            {
                pendingSegment = true;
                event->accept();
                return;
            }
            beginTargets({this});
            grabMouse();
            event->accept();
            return;
        }
        QSplitterHandle::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (rebuilding) { event->accept(); return; }
        pointerHovered = rect().contains(event->pos());
        updateHighlight();
        const auto global = internal::globalPositionOf(event);
        if (!targets.isEmpty())
        {
            if (!(event->buttons() & Qt::LeftButton)) { finish(); return; }
            if (!moveTargets(global, false)) return;
            event->accept();
            return;
        }
        if (pendingSegment)
        {
            if (!(event->buttons() & Qt::LeftButton)) { finish(); return; }
            if ((global - pressGlobal).manhattanLength() >= QApplication::startDragDistance())
            {
                pendingSegment = false;
                startSegmentRebuild();
            }
            event->accept();
            return;
        }
        auto handles = nearby(global);
        const bool crossing = !handles.isEmpty();
        if (!crossing && (event->modifiers() & Qt::ShiftModifier)) handles = lineHandles();
        setPreview(handles.size() > 1 ? handles : QList<DockSplitterHandle*>());
        hoverSpan = handles.size() > 1 ? QRect() : segmentSpan(global);
        update();
        setCursor(crossing ? Qt::SizeAllCursor
                           : (orientation() == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor));
        QSplitterHandle::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (rebuilding) { event->accept(); return; }
        if (event->button() == Qt::LeftButton) { pressed = false; updateHighlight(); }
        if (event->button() == Qt::LeftButton && !targets.isEmpty())
        {
            if (!moveTargets(internal::globalPositionOf(event), true)) return;
            {
                QString line;
                for (const auto& target : targets)
                    if (target.handle)
                        for (auto* q : target.handle->collinearNeighbors())
                            line += QStringLiteral(" %1 vs %2").arg(across(target.handle->orientation(), target.handle->mapToGlobal(QPoint())))
                                        .arg(across(q->orientation(), q->mapToGlobal(QPoint())));
                qInfo().noquote() << "SEAMPROTO release" << line;
            }
            finish();
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton && pendingSegment)
        {
            finish();
            event->accept();
            return;
        }
        QSplitterHandle::mouseReleaseEvent(event);
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide
            || event->type() == QEvent::WindowDeactivate)
        {
            pressed = false;
            pendingSegment = false;
            intersectionHovered = false;
            pointerHovered = false;
            clearTargets();
            setPreview({});
            updateHighlight();
        }
        else if (event->type() == QEvent::Leave)
        {
            pointerHovered = false;
            setPreview({});
            updateHighlight();
        }
        else if (event->type() == QEvent::Enter)
        {
            pointerHovered = true;
            updateHighlight();
        }
        return QSplitterHandle::event(event);
    }

public:
    ~DockSplitterHandle() override { clearTargets(); setPreview({}); }

    DockSplitterHandle(Qt::Orientation orientation, QSplitter* parent)
        : QSplitterHandle(orientation, parent)
    {
        static bool dumpScheduled = false;
        if (!dumpScheduled)
        {
            dumpScheduled = true;
            for (int delay : {20000, -1})
                QTimer::singleShot(delay < 0 ? 0 : delay, qApp, [delay] {
                    if (delay < 0) return;
                    std::function<void(QWidget*, int)> dump = [&](QWidget* w, int depth) {
                        const QRect g(w->mapToGlobal(QPoint()), w->size());
                        QString line = QString(depth * 2, QLatin1Char(' ')) + QString::fromLatin1(w->metaObject()->className())
                            + QStringLiteral(" '%1' vis=%2 hid=%3 g=%4,%5 %6x%7").arg(w->objectName()).arg(w->isVisible()).arg(w->isHidden())
                                .arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height());
                        auto* s = qobject_cast<QSplitter*>(w);
                        if (s)
                        {
                            line += QStringLiteral(" %1 sizes=").arg(s->orientation() == Qt::Horizontal ? "H" : "V");
                            for (int v : s->sizes()) line += QString::number(v) + QLatin1Char(',');
                            for (int i = 1; i < s->count(); ++i)
                                line += QStringLiteral(" h%1:%2,%3%4").arg(i).arg(s->handle(i)->mapToGlobal(QPoint()).x()).arg(s->handle(i)->mapToGlobal(QPoint()).y()).arg(s->handle(i)->isVisible() ? "" : "(hidden)");
                        }
                        qInfo().noquote() << "SEAMTREE" << line;
                        if (s)
                            for (int i = 0; i < s->count(); ++i) dump(s->widget(i), depth + 1);
                    };
                    for (QWidget* top : QApplication::topLevelWidgets())
                        for (auto* s : top->findChildren<CDockSplitter*>())
                            if (!qobject_cast<CDockSplitter*>(s->parentWidget()))
                                dump(s, 0);
                });
        }
        setMouseTracking(true);
        setProperty("ads-splitter-highlight-managed", true);
        highlightDelay.setSingleShot(true);
        highlightDelay.setInterval(200);
        connect(&highlightDelay, &QTimer::timeout, this, [this] { animateHighlight(); });
        highlightAnimation.setDuration(120);
        highlightAnimation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&highlightAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            highlightOpacity = value.toReal();
            update();
        });
    }
};

QSplitterHandle* CDockSplitter::createHandle()
{
    return new DockSplitterHandle(orientation(), this);
}

/**
 * Private dock splitter data
 */
struct DockSplitterPrivate
{
	CDockSplitter* _this;
	int VisibleContentCount = 0;

	DockSplitterPrivate(CDockSplitter* _public) : _this(_public) {}
};

//============================================================================
CDockSplitter::CDockSplitter(QWidget *parent)
	: QSplitter(parent),
	  d(new DockSplitterPrivate(this))
{
    setProperty("ads-splitter", QVariant(true));
	setChildrenCollapsible(false);
}


//============================================================================
CDockSplitter::CDockSplitter(Qt::Orientation orientation, QWidget *parent)
	: QSplitter(orientation, parent),
	  d(new DockSplitterPrivate(this))
{

}

//============================================================================
CDockSplitter::~CDockSplitter()
{
    ADS_PRINT("~CDockSplitter");
	delete d;
}


//============================================================================
bool CDockSplitter::hasVisibleContent() const
{
	// TODO Cache or precalculate this to speed up
	for (int i = 0; i < count(); ++i)
	{
		if (!widget(i)->isHidden())
		{
			return true;
		}
	}

	return false;
}


//============================================================================
QWidget* CDockSplitter::firstWidget() const
{
	return (count() > 0) ? widget(0) : nullptr;
}


//============================================================================
QWidget* CDockSplitter::lastWidget() const
{
	return (count() > 0) ? widget(count() - 1) : nullptr;
}

//============================================================================
bool CDockSplitter::isResizingWithContainer() const
{
    for (auto area : findChildren<CDockAreaWidget*>())
    {
        if(area->isCentralWidgetArea())
        {
            return true;
        }
    }

    return false;
}

} // namespace ads

//---------------------------------------------------------------------------
// EOF DockSplitter.cpp
