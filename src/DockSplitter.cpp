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
#include <QDebug>
#include <QChildEvent>
#include <QHash>
#include <QVariant>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QPainter>
#include <QVariantAnimation>
#include <QTimer>
#include <QSignalBlocker>
#include <QSplitterHandle>
#include "DockAreaWidget.h"
#include "DockManager.h"

namespace ads
{
namespace
{
constexpr int AlignTolerance = 2;
constexpr int SnapDistance = 10;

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

CDockSplitter* effectiveSplitter(QWidget* w)
{
    auto* s = qobject_cast<CDockSplitter*>(w);
    while (s)
    {
        QWidget* only = nullptr;
        int visible = 0;
        for (int i = 0; i < s->count(); ++i)
        {
            if (!s->widget(i)->isHidden())
            {
                ++visible;
                only = s->widget(i);
            }
        }
        auto* next = visible == 1 ? qobject_cast<CDockSplitter*>(only) : nullptr;
        if (!next) return s;
        s = next;
    }
    return nullptr;
}

CDockSplitter* sideSplitter(Qt::Orientation o, QWidget* w, bool leading)
{
    for (;;)
    {
        auto* x = effectiveSplitter(w);
        if (!x || x->orientation() != o) return x;
        if (x != w) return nullptr;
        w = x->widget(leading ? x->count() - 1 : 0);
        if (!w || w->isHidden()) return nullptr;
    }
}

bool hoistable(QSplitter* s, QWidget* w)
{
    return effectiveSplitter(w) == w && static_cast<QSplitter*>(w)->orientation() == s->orientation();
}

void hoist(QSplitter* s, int index)
{
    auto* inner = static_cast<QSplitter*>(s->widget(index));
    QList<int> sizes = s->sizes();
    const QList<int> innerSizes = inner->sizes();
    sizes.removeAt(index);
    for (int i = 0; i < innerSizes.size(); ++i)
    {
        QWidget* w = inner->widget(0);
        const bool wasHidden = w->isHidden();
        sizes.insert(index + i, innerSizes[i]);
        s->insertWidget(index + i, w);
        w->setHidden(wasHidden);
    }
    delete inner;
    s->setSizes(sizes);
}

void flatten(QSplitter* s)
{
    for (int i = 0; i < s->count();)
    {
        if (hoistable(s, s->widget(i))) hoist(s, i);
        else ++i;
    }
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
    QList<QPointer<DockSplitterHandle>> previewTargets;
    QList<QPointer<DockSplitterHandle>> line;
    bool lineJoined = false;
    QPoint dragGlobal;
    bool intersectionActive = false;
    bool intersectionHovered = false;
    bool pointerHovered = false;
    bool pressed = false;
    bool watchingKeys = false;
    bool pendingSegment = false;
    bool rebuilding = false;
    bool releasedDuringRebuild = false;
    QPoint releaseGlobal;
    Qt::KeyboardModifiers releaseModifiers;
    QPoint pressGlobal;
    QRect hoverSpan;
    QPoint hoverGlobal;
    QVariantAnimation highlightAnimation;
    QTimer highlightDelay;
    qreal highlightOpacity = 0.0;
    bool highlightVisible = false;

    Qt::CursorShape splitCursor() const
    {
        return orientation() == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor;
    }

    void updateHighlight()
    {
        updateJunctions();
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

    void showHighlightNow()
    {
        highlightDelay.stop();
        highlightAnimation.stop();
        highlightOpacity = 1.0;
        update();
        updateJunctions();
    }

    void setPreview(const QList<DockSplitterHandle*>& handles, bool immediate = false)
    {
        QList<QPointer<DockSplitterHandle>> next;
        for (auto* handle : handles) next.append(handle);
        for (const auto& handle : previewTargets)
        {
            if (handle && !next.contains(handle))
            {
                handle->intersectionHovered = false;
                handle->updateHighlight();
            }
        }
        previewTargets = next;
        for (const auto& handle : previewTargets)
        {
            handle->intersectionHovered = true;
            handle->updateHighlight();
            if (immediate) handle->showHighlightNow();
            handle->update();
        }
    }

    void clearTargets()
    {
        const auto previous = targets;
        targets.clear();
        for (const auto& target : previous)
        {
            if (auto* h = target.handle.data())
            {
                static_cast<CDockSplitter*>(h->splitter())->setRubberBand(-1);
                h->intersectionActive = false;
                h->updateHighlight();
            }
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
        {
            for (int i = 0; i < splitters[n]->count(); ++i)
                if (auto* child = qobject_cast<CDockSplitter*>(splitters[n]->widget(i)))
                    splitters.append(child);
        }
        for (auto* s : splitters)
        {
            for (int i = 1; i < s->count(); ++i)
            {
                auto* h = dynamic_cast<DockSplitterHandle*>(s->handle(i));
                if (h && h->isVisible() && h->isEnabled()) result.append(h);
            }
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
        {
            if (h != this && h->orientation() == orientation()
                && qAbs(centerAcross(h) - mine) <= AlignTolerance)
                candidates.append(h);
        }
        QList<DockSplitterHandle*> result{const_cast<DockSplitterHandle*>(this)};
        const auto extent = alongExtent();
        int lo = extent.first, hi = extent.second;
        const int gap = splitter()->handleWidth() + 2;
        for (bool grew = true; grew;)
        {
            grew = false;
            for (auto* h : candidates)
            {
                if (result.contains(h)) continue;
                const auto other = h->alongExtent();
                if (other.first > hi + gap || other.second < lo - gap) continue;
                result.append(h);
                lo = qMin(lo, other.first);
                hi = qMax(hi, other.second);
                grew = true;
            }
        }
        return result;
    }

    QList<DockSplitterHandle*> collinearNeighbors() const
    {
        QList<DockSplitterHandle*> result;
        const auto extent = alongExtent();
        const int gap = splitter()->handleWidth() + 2;
        for (auto* h : allHandles())
        {
            if (h == this || h->orientation() != orientation()) continue;
            const auto other = h->alongExtent();
            if (qAbs(other.first - extent.second) <= gap || qAbs(other.second - extent.first) <= gap)
                result.append(h);
        }
        return result;
    }

    bool lit() const { return intersectionActive || intersectionHovered; }

    QRect bridgeGap(const DockSplitterHandle* a, const DockSplitterHandle* b) const
    {
        const QRect ga(a->mapToGlobal(QPoint()), a->size());
        const QRect gb(b->mapToGlobal(QPoint()), b->size());
        const QRect gap = a->orientation() == Qt::Horizontal
            ? QRect(QPoint(ga.left(), ga.bottom() + 1), QPoint(ga.right(), gb.top() - 1))
            : QRect(QPoint(ga.right() + 1, ga.top()), QPoint(gb.left() - 1, ga.bottom()));
        return gap.translated(-mapToGlobal(QPoint())).intersected(rect());
    }

    bool paintsWhole() const { return lit() || !hoverSpan.isValid(); }

    QList<QPair<DockSplitterHandle*, DockSplitterHandle*>> bridges() const
    {
        QList<DockSplitterHandle*> line;
        for (auto* h : allHandles())
            if (h->orientation() != orientation() && h->highlightOpacity > 0.0 && h->paintsWhole()) line.append(h);
        QList<QPair<DockSplitterHandle*, DockSplitterHandle*>> result;
        for (auto* a : line)
        {
            const int end = a->alongExtent().second;
            const int gap = a->splitter()->handleWidth() + 2;
            for (auto* b : line)
            {
                const int start = b->alongExtent().first;
                if (start <= end || start - end > gap || qAbs(centerAcross(b) - centerAcross(a)) > AlignTolerance)
                    continue;
                if (!bridgeGap(a, b).isEmpty()) result.append(qMakePair(a, b));
            }
        }
        return result;
    }

    void updateJunctions()
    {
        const int reach = splitter()->handleWidth() + 2;
        const QRect mine = QRect(mapToGlobal(QPoint()), size()).adjusted(-reach, -reach, reach, reach);
        for (auto* k : allHandles())
            if (k->orientation() != orientation() && QRect(k->mapToGlobal(QPoint()), k->size()).intersects(mine))
                k->update();
    }

    void watchKeys()
    {
        const bool watch = pointerHovered || pressed;
        if (watch == watchingKeys) return;
        watchingKeys = watch;
        if (watch) qApp->installEventFilter(this);
        else qApp->removeEventFilter(this);
    }

    void setPointerHovered(bool hovered)
    {
        pointerHovered = hovered;
        watchKeys();
    }

    void hover(const QPoint& global, bool shift)
    {
        hoverGlobal = global;
        auto handles = nearby(global);
        const bool crossing = !handles.isEmpty();
        const bool line = !crossing && shift;
        if (line) handles = lineHandles();
        setPreview(handles, line && highlightOpacity > 0.0);
        hoverSpan = crossing || line ? QRect() : segmentSpan(global);
        update();
        updateJunctions();
        setCursor(crossing ? Qt::SizeAllCursor : splitCursor());
    }

    QList<Crossing> crossings() const
    {
        auto* s = splitter();
        const int j = s->indexOf(const_cast<DockSplitterHandle*>(this));
        if (s->widget(j - 1)->isHidden()) return {};
        auto* a = sideSplitter(s->orientation(), s->widget(j - 1), true);
        auto* b = sideSplitter(s->orientation(), s->widget(j), false);
        if (!a || !b) return {};
        QList<DockSplitterHandle*> as, bs;
        seamHandles(a, as);
        seamHandles(b, bs);
        QList<Crossing> result;
        for (auto* ha : as)
        {
            const int ca = centerAcross(ha);
            for (auto* hb : bs)
            {
                if (qAbs(centerAcross(hb) - ca) <= AlignTolerance)
                    result.append({ca, ha->splitter()->indexOf(ha), hb->splitter()->indexOf(hb)});
            }
        }
        return result;
    }

    static void seamHandles(QSplitter* s, QList<DockSplitterHandle*>& out)
    {
        for (int k = 0; k < s->count(); ++k)
        {
            auto* h = dynamic_cast<DockSplitterHandle*>(s->handle(k));
            if (k > 0 && h && h->isVisible()) out.append(h);
            if (hoistable(s, s->widget(k))) seamHandles(static_cast<QSplitter*>(s->widget(k)), out);
        }
    }

    QRect segmentSpan(const QPoint& global) const
    {
        const auto cs = crossings();
        if (cs.isEmpty()) return {};
        const int t = along(orientation(), global);
        const auto extent = alongExtent();
        int lo = extent.first, hi = extent.second;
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

    static DockSplitterHandle* hoistSides(DockSplitterHandle* h)
    {
        auto* s = h->splitter();
        int j = s->indexOf(h);
        for (;;)
        {
            if (hoistable(s, s->widget(j)))
            {
                hoist(s, j);
                continue;
            }
            if (!hoistable(s, s->widget(j - 1)))
            {
                flatten(effectiveSplitter(s->widget(j - 1)));
                flatten(effectiveSplitter(s->widget(j)));
                return static_cast<DockSplitterHandle*>(s->handle(j));
            }
            const int n = static_cast<QSplitter*>(s->widget(j - 1))->count();
            hoist(s, j - 1);
            j += n - 1;
        }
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
        auto take = [&](QSplitter* x, int from, int to, QList<int>& sizes) {
            const QList<int> all = x->sizes();
            QList<QWidget*> r;
            for (int i = from; i < to; ++i)
            {
                r.append(x->widget(i));
                sizes.append(all[i]);
                hidden.insert(x->widget(i), x->widget(i)->isHidden());
            }
            return r;
        };
        auto extent = [&](const QList<QWidget*>& ws, const QList<int>& sizes) {
            int sum = 0, visible = 0;
            for (int i = 0; i < ws.size(); ++i)
            {
                if (hidden.value(ws[i])) continue;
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
        const auto al = take(a, 0, c.a, alSizes);
        const auto ar = take(a, c.a, a->count(), arSizes);
        const auto bl = take(b, 0, c.b, blSizes);
        const auto br = take(b, c.b, b->count(), brSizes);
        const QList<int> pSizes{extent(al, alSizes), extent(ar, arSizes)};
        QWidget* movedAR = wrap(ar, arSizes);
        QWidget* movedBL = wrap(bl, blSizes);
        if (al.size() > 1) a->insertWidget(0, wrap(al, alSizes));
        if (br.size() > 1) b->insertWidget(0, wrap(br, brSizes));
        a->setOrientation(o);
        b->setOrientation(o);
        a->addWidget(movedBL);
        b->insertWidget(0, movedAR);
        QSplitter* host = s;
        QList<int> next;
        if (s->count() == 2)
        {
            s->setOrientation(p);
        }
        else
        {
            QHash<QWidget*, int> before;
            for (int i = 0; i < s->count(); ++i) before.insert(s->widget(i), sSizes[i]);
            auto* inserted = makeDockSplitter(p);
            created.append(inserted);
            s->insertWidget(j - 1, inserted);
            inserted->addWidget(aOuter);
            inserted->addWidget(bOuter);
            before.insert(inserted, sSizes[j - 1] + hw + sSizes[j]);
            for (int i = 0; i < s->count(); ++i) next.append(before.value(s->widget(i)));
            host = inserted;
        }
        for (int i = created.size() - 1; i >= 0; --i) created[i]->show();
        for (auto it = hidden.cbegin(); it != hidden.cend(); ++it) it.key()->setVisible(!it.value());
        if (!next.isEmpty()) s->setSizes(next);
        host->setSizes(pSizes);
        a->setSizes({sSizes[j - 1], sSizes[j]});
        b->setSizes({sSizes[j - 1], sSizes[j]});
        const QSignalBlocker blockHost(host), blockA(a), blockB(b);
        static_cast<DockSplitterHandle*>(host->handle(1))->moveToGlobal(crossAt);
        static_cast<DockSplitterHandle*>(a->handle(1))->moveToGlobal(seamAt);
        static_cast<DockSplitterHandle*>(b->handle(1))->moveToGlobal(seamAt);
        const bool mirrored = p == Qt::Horizontal && host->isRightToLeft();
        return static_cast<DockSplitterHandle*>(((t < c.along) != mirrored ? a : b)->handle(1));
    }

    void startSegmentRebuild(const QPoint& current)
    {
        const int offset = across(orientation(), pressGlobal) - across(orientation(), mapToGlobal(QPoint()));
        const int t = along(orientation(), pressGlobal);
        const QPoint press = pressGlobal;
        rebuilding = true;
        releasedDuringRebuild = false;
        pressed = false;
        watchKeys();
        updateHighlight();
        QPointer<DockSplitterHandle> self(this);
        QTimer::singleShot(0, window(), [self, offset, t, press, current] {
            if (!self || !self->rebuilding) return;
            self->rebuilding = false;
            const bool released = self->releasedDuringRebuild;
            const QPoint end = released ? self->releaseGlobal : current;
            const auto modifiers = released ? self->releaseModifiers : QGuiApplication::keyboardModifiers();
            DockSplitterHandle* cur = self;
            QSplitter* origin = cur->splitter();
            QWidget* top = cur->window();
            const QPointer<QWidget> focus = top->focusWidget();
            const bool updates = top->updatesEnabled();
            top->setUpdatesEnabled(false);
            auto cs = cur->crossings();
            for (int remaining = cs.size(); remaining > 0 && !cs.isEmpty(); --remaining)
            {
                cur = hoistSides(cur);
                cs = cur->crossings();
                if (cs.isEmpty()) break;
                cur = splitAt(cur->splitter(), cur->splitter()->indexOf(cur), cs.constFirst(), t);
                cs = cur->crossings();
            }
            top->setUpdatesEnabled(updates);
            const QPointer<DockSplitterHandle> next(cur);
            cur->rebuilding = true;
            Q_EMIT origin->splitterMoved(origin->sizes().constFirst(), 1);
            if (next && next->rebuilding)
            {
                next->rebuilding = false;
                next->beginSegmentDrag(press, offset, end, released, modifiers);
            }
            if (focus) focus->setFocus();
        });
    }

    void beginSegmentDrag(const QPoint& press, int offset, const QPoint& current, bool released,
                          Qt::KeyboardModifiers modifiers)
    {
        pressGlobal = press;
        dragGlobal = press;
        pressed = true;
        watchKeys();
        hoverSpan = {};
        targets = {{this, across(orientation(), press) - offset}};
        setLine(lineHandles());
        updateHighlight();
        grabMouse();
        if (moveTargets(current, false, modifiers) && released) releaseAt(current, modifiers);
    }

    void releaseAt(const QPoint& global, Qt::KeyboardModifiers modifiers)
    {
        pressed = false;
        updateHighlight();
        if (!targets.isEmpty() && !moveTargets(global, true, modifiers)) return;
        finish();
    }

    void setLine(const QList<DockSplitterHandle*>& handles)
    {
        line.clear();
        lineJoined = false;
        for (auto* h : handles)
            if (h != this) line.append(h);
    }

    bool syncLine(bool shift)
    {
        if (shift == lineJoined) return true;
        lineJoined = shift;
        QPointer<DockSplitterHandle> guard(this);
        const auto members = line;
        for (const auto& h : members)
        {
            if (!h) continue;
            if (shift)
            {
                beginTargets({h});
                h->showHighlightNow();
                continue;
            }
            QList<Target> kept;
            int start = 0;
            for (const auto& target : targets)
            {
                if (target.handle == h) start = target.start;
                else kept.append(target);
            }
            targets = kept;
            static_cast<CDockSplitter*>(h->splitter())->setRubberBand(-1);
            h->intersectionActive = false;
            h->updateHighlight();
            if (h->opaqueResize()) h->moveToGlobal(start);
            if (!guard || !pressed) return false;
        }
        return true;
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

    int grabMargin() const
    {
        const QMargins m = contentsMargins();
        if (orientation() == Qt::Vertical) return m.top();
        return splitter()->isRightToLeft() ? -m.left() : m.left();
    }

    int splitterPosition(int global) const
    {
        const Qt::Orientation o = orientation();
        const int rtlOffset = o == Qt::Horizontal && splitter()->isRightToLeft() ? width() : 0;
        return across(o, splitter()->mapFromGlobal(acrossPoint(o, global))) + rtlOffset;
    }

    void moveToGlobal(int global)
    {
        QPointer<DockSplitterHandle> guard(this);
        const int position = splitterPosition(global) + grabMargin();
        moveSplitter(position);
        if (!guard) return;
        const int error = global - across(orientation(), mapToGlobal(QPoint()));
        if (error != 0) moveSplitter(position + error);
    }

    int snappedDelta(const QList<Target>& group, const QList<DockSplitterHandle*>& moving, int want,
                     DockSplitterHandle*& partner) const
    {
        int best = SnapDistance + 1;
        int result = want;
        for (const auto& target : group)
        {
            for (auto* q : target.handle->collinearNeighbors())
            {
                if (moving.contains(q)) continue;
                const int d = across(q->orientation(), q->mapToGlobal(QPoint())) - (target.start + want);
                if (qAbs(d) >= best) continue;
                best = qAbs(d);
                partner = q;
                result = want + d;
            }
        }
        return result;
    }

    bool moveTargets(const QPoint& global, bool commit, Qt::KeyboardModifiers modifiers)
    {
        dragGlobal = global;
        if (!commit && !syncLine(modifiers & Qt::ShiftModifier)) return false;
        const auto activeTargets = targets;
        QPointer<DockSplitterHandle> guard(this);
        QList<QPointer<DockSplitterHandle>> snapped;
        for (const Qt::Orientation o : {Qt::Horizontal, Qt::Vertical})
        {
            QList<Target> group;
            QList<DockSplitterHandle*> moving;
            for (const auto& target : activeTargets)
            {
                auto* h = target.handle.data();
                if (!h || !h->isVisible() || h->orientation() != o) continue;
                group.append(target);
                moving.append(h);
            }
            int want = across(o, global) - across(o, pressGlobal);
            DockSplitterHandle* partner = nullptr;
            if (want != 0 && !(modifiers & Qt::ControlModifier)) want = snappedDelta(group, moving, want, partner);
            int allowed = want;
            for (const auto& target : group)
            {
                auto* h = target.handle.data();
                const int position = h->splitterPosition(target.start + want) + h->grabMargin();
                const int legal = h->closestLegalPosition(position) - position + want;
                allowed = want > 0 ? qMin(allowed, legal) : qMax(allowed, legal);
            }
            if (partner && allowed == want) snapped.append(partner);
            for (const auto& target : group)
            {
                auto* h = target.handle.data();
                if (!h || (commit && h->opaqueResize())) continue;
                if (commit || h->opaqueResize())
                {
                    h->moveToGlobal(target.start + allowed);
                }
                else
                {
                    const int rtlOffset = o == Qt::Horizontal && h->splitter()->isRightToLeft() ? h->width() : 0;
                    const int position = h->splitterPosition(target.start + allowed);
                    static_cast<CDockSplitter*>(h->splitter())->setRubberBand(
                        h->closestLegalPosition(position) - rtlOffset);
                }
                if (!guard) return false;
                if (targets.isEmpty()) return true;
            }
        }
        QList<DockSplitterHandle*> partners;
        for (const auto& h : snapped)
            if (h) partners.append(h);
        setPreview(partners, true);
        return true;
    }

    void finish()
    {
        pressed = false;
        rebuilding = false;
        watchKeys();
        pendingSegment = false;
        line.clear();
        lineJoined = false;
        clearTargets();
        setPreview({});
        updateHighlight();
        if (mouseGrabber() == this) releaseMouse();
        setCursor(splitCursor());
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QSplitterHandle::paintEvent(event);
        QPainter painter(this);
        const QColor color = palette().color(QPalette::Active, QPalette::Highlight);
        if (highlightOpacity > 0.0)
        {
            painter.setOpacity(highlightOpacity);
            const bool whole = intersectionActive || intersectionHovered || !hoverSpan.isValid();
            painter.fillRect(whole ? rect() : hoverSpan, color);
        }
        for (const auto& bridge : bridges())
        {
            painter.setOpacity(qMin(bridge.first->highlightOpacity, bridge.second->highlightOpacity));
            painter.fillRect(bridgeGap(bridge.first, bridge.second), color);
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (rebuilding)
        {
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton)
        {
            pressed = true;
            watchKeys();
            updateHighlight();
            pressGlobal = internal::globalPositionOf(event);
            auto handles = nearby(pressGlobal);
            const bool crossing = !handles.isEmpty();
            setPreview({});
            const bool shift = event->modifiers() & Qt::ShiftModifier;
            if (!crossing && !shift && !crossings().isEmpty())
            {
                pendingSegment = true;
                event->accept();
                return;
            }
            dragGlobal = pressGlobal;
            setLine(crossing ? QList<DockSplitterHandle*>() : lineHandles());
            beginTargets(crossing ? handles : QList<DockSplitterHandle*>{this});
            syncLine(shift);
            setCursor(crossing ? Qt::SizeAllCursor : splitCursor());
            grabMouse();
            event->accept();
            return;
        }
        QSplitterHandle::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (rebuilding)
        {
            event->accept();
            return;
        }
        setPointerHovered(rect().contains(event->pos()));
        updateHighlight();
        const auto global = internal::globalPositionOf(event);
        if (!targets.isEmpty())
        {
            if (!(event->buttons() & Qt::LeftButton))
            {
                finish();
                return;
            }
            if (!moveTargets(global, false, event->modifiers())) return;
            event->accept();
            return;
        }
        if (pendingSegment)
        {
            if (!(event->buttons() & Qt::LeftButton))
            {
                finish();
                return;
            }
            if ((global - pressGlobal).manhattanLength() >= QApplication::startDragDistance())
            {
                pendingSegment = false;
                startSegmentRebuild(global);
            }
            event->accept();
            return;
        }
        hover(global, event->modifiers() & Qt::ShiftModifier);
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (rebuilding)
        {
            if (event->button() == Qt::LeftButton)
            {
                releasedDuringRebuild = true;
                releaseGlobal = internal::globalPositionOf(event);
                releaseModifiers = event->modifiers();
            }
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton)
        {
            releaseAt(internal::globalPositionOf(event), event->modifiers());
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
            intersectionHovered = false;
            setPointerHovered(false);
            finish();
        }
        else if (event->type() == QEvent::Leave)
        {
            setPointerHovered(false);
            setPreview({});
            updateHighlight();
        }
        else if (event->type() == QEvent::Enter)
        {
            setPointerHovered(true);
            updateHighlight();
        }
        return QSplitterHandle::event(event);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)
            && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Shift && !rebuilding)
        {
            const bool shift = event->type() == QEvent::KeyPress;
            if (!pressed) hover(hoverGlobal, shift);
            else if (!targets.isEmpty())
            {
                auto modifiers = QGuiApplication::keyboardModifiers();
                modifiers.setFlag(Qt::ShiftModifier, shift);
                if (!moveTargets(dragGlobal, false, modifiers)) return true;
            }
        }
        return QSplitterHandle::eventFilter(watched, event);
    }

    void moveEvent(QMoveEvent* event) override
    {
        QSplitterHandle::moveEvent(event);
        updateJunctions();
    }

public:
    ~DockSplitterHandle() override
    {
        clearTargets();
        setPreview({});
    }

    DockSplitterHandle(Qt::Orientation orientation, QSplitter* parent)
        : QSplitterHandle(orientation, parent)
    {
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
            updateJunctions();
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
