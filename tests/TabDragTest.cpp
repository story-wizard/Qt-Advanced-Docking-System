/*******************************************************************************
** [Wizard NLE fork] Tests for panel tab reordering before detachment.
*******************************************************************************/

#include <QtTest/QtTest>

#include <algorithm>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollBar>
#include <QSignalSpy>
#include <QVariantAnimation>

#include "DockAreaTabBar.h"
#include "DockAreaTitleBar.h"
#include "DockAreaWidget.h"
#include "FloatingDragPreview.h"
#include "FloatingDockContainer.h"
#include "DockManager.h"
#include "DockOverlay.h"
#include "DockWidget.h"
#include "DockWidgetTab.h"

using namespace ads;

namespace
{

class WidgetLifecycleCounter : public QObject
{
public:
	int ParentChanges = 0;
	int Shows = 0;
	int Hides = 0;

	void reset()
	{
		ParentChanges = 0;
		Shows = 0;
		Hides = 0;
	}

protected:
	bool eventFilter(QObject* Watched, QEvent* Event) override
	{
		Q_UNUSED(Watched)
		switch (Event->type())
		{
		case QEvent::ParentChange:
			++ParentChanges;
			break;
		case QEvent::Show:
			++Shows;
			break;
		case QEvent::Hide:
			++Hides;
			break;
		default:
			break;
		}
		return false;
	}
};

void sendMouseEvent(QWidget* Target, QEvent::Type Type,
	const QPoint& GlobalPos, Qt::MouseButton Button, Qt::MouseButtons Buttons)
{
	const QPoint LocalPos = Target->mapFromGlobal(GlobalPos);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	QMouseEvent Event(Type, QPointF(LocalPos), QPointF(GlobalPos), Button,
		Buttons, Qt::NoModifier);
#else
	QMouseEvent Event(Type, LocalPos, GlobalPos, Button, Buttons,
		Qt::NoModifier);
#endif
	QApplication::sendEvent(Target, &Event);
}

CDockWidget* makeDockWidget(CDockManager& Manager, const QString& Title)
{
	auto DockWidget = Manager.createDockWidget(Title);
	DockWidget->setWidget(new QLabel(Title));
	return DockWidget;
}

bool tabSlidesSettled(CDockAreaTabBar* TabBar)
{
	const auto Animations = TabBar->findChildren<QVariantAnimation*>(
		QString(), Qt::FindDirectChildrenOnly);
	return std::all_of(Animations.cbegin(), Animations.cend(),
		[](const QVariantAnimation* Animation)
		{
			return Animation->state() != QAbstractAnimation::Running;
		});
}

bool anyDockOverlayVisible(CDockManager& Manager)
{
	const auto Overlays = Manager.findChildren<CDockOverlay*>();
	return std::any_of(Overlays.cbegin(), Overlays.cend(),
		[](const CDockOverlay* Overlay) { return Overlay->isVisible(); });
}

bool anyOutlineOnlyDockOverlayVisible(CDockManager& Manager)
{
	const auto Overlays = Manager.findChildren<CDockOverlay*>();
	return std::any_of(Overlays.cbegin(), Overlays.cend(),
		[](const CDockOverlay* Overlay)
		{
			return Overlay->isVisible()
				&& Overlay->dropPreviewOutlineOnly();
		});
}

}

class TabDragTest : public QObject
{
	Q_OBJECT

private slots:
	void floatingSplit_recombineTabs_data();
	void floatingSplit_recombineTabs();
	void restoreState_restoresFocusedDock();
	void inactiveTab_clickActivatesOnlyOnRelease();
	void inactiveTab_reordersWithoutActivation();
	void horizontalDrag_usesOverlapHysteresisAndStaysOnTabRail();
	void externalPreview_preservesCurrentTab_data();
	void externalPreview_preservesCurrentTab();
	void externalPreview_shiftsTabsWithoutChangingPanelState();
	void externalPreview_rapidReversalRetargetsInFlightSlide();
	void externalPreview_tabRemovalCancelsInFlightSlides();
	void externalPreview_wideSlotKeepsDestinationTabVisible();
	void floatingDrag_reenteringSourceHeaderResumesTabReorder_data();
	void floatingDrag_reenteringSourceHeaderResumesTabReorder();
	void floatingDrag_enteringAnotherHeaderPreviewsUntilRelease();
	void floatingDrag_overlaysDisabledIgnoresAnotherHeader();
	void floatingDrag_singleTabSourceUsesLiveTabSnapshot_data();
	void floatingDrag_singleTabSourceUsesLiveTabSnapshot();
	void floatingDrag_inactiveTabUsesVisibleSourceAreaSize();
	void floatingDrag_invalidatedGestureCancels_data();
	void floatingDrag_invalidatedGestureCancels();
};

void TabDragTest::floatingSplit_recombineTabs_data()
{
	QTest::addColumn<bool>("NativeContent");
	QTest::addColumn<bool>("CenterMarker");
	QTest::newRow("widgets-header") << false << false;
	QTest::newRow("native-widgets-header") << true << false;
	QTest::newRow("widgets-center") << false << true;
	QTest::newRow("native-widgets-center") << true << true;
}

void TabDragTest::floatingSplit_recombineTabs()
{
	QFETCH(bool, NativeContent);
	QFETCH(bool, CenterMarker);
	struct ConfigRestorer
	{
		CDockManager::ConfigFlags Flags = CDockManager::configFlags();
		~ConfigRestorer() { CDockManager::setConfigFlags(Flags); }
	} RestoreConfig;
	CDockManager::setConfigFlag(CDockManager::AlwaysShowTabs, false);
	class TestManager : public CDockManager
	{
	public:
		using CDockManager::dockAreaOverlay;
		using CDockManager::containerOverlay;
	};
	TestManager Manager;
	// Establish the parent window before creating a floating QDockWidget.
	// Qt 6 on Linux otherwise hides its content during the parent's first show.
	Manager.resize(300, 300);
	Manager.move(900, 100);
	Manager.show();
	QApplication::processEvents();
	auto First = makeDockWidget(Manager, "First");
	auto Second = makeDockWidget(Manager, "Second");
	if (NativeContent)
	{
		First->widget()->setAttribute(Qt::WA_NativeWindow);
		Second->widget()->setAttribute(Qt::WA_NativeWindow);
	}
	QPointer<CFloatingDockContainer> Floating = Manager.addDockWidgetFloating(First);
	auto Area = First->dockAreaWidget();
	Manager.addDockWidgetTabToArea(Second, Area);
	Floating->resize(700, 700);
	// Offscreen platforms do not reliably report native window stacking.
	// Keep the manager outside the floating window so hit testing is unambiguous.
	Floating->move(50, 50);
	Floating->show();
	QApplication::processEvents();
	auto Container = Floating->dockContainer();
	QVERIFY(Floating->isVisible());
	QVERIFY(Container->isVisible());
	QVERIFY(Area->isVisible());
	// Split using the same tab gesture as the reported sequence.
	auto SplitTab = Second->tabWidget();
	const QPoint SplitPress = SplitTab->mapToGlobal(SplitTab->rect().center());
	sendMouseEvent(SplitTab, QEvent::MouseButtonPress, SplitPress,
		Qt::LeftButton, Qt::LeftButton);
	// Deferred overlay refreshes read the live cursor, not synthetic event positions.
	const QPoint Center = Area->mapToGlobal(Area->rect().center());
	QCursor::setPos(Center);
	sendMouseEvent(SplitTab, QEvent::MouseMove, Center,
		Qt::NoButton, Qt::LeftButton);
	sendMouseEvent(SplitTab, QEvent::MouseMove, Center,
		Qt::NoButton, Qt::LeftButton);
	QApplication::processEvents();
	QCOMPARE(SplitTab->dragState(), DraggingFloatingWidget);
	QPoint Bottom;
	// Hit the actual marker geometry: native floating title bars and platform
	// styles can offset the container cross relative to the dock area's center.
	for (auto Widget : Manager.containerOverlay()->parentWidget()->findChildren<QWidget*>())
	{
		const QPoint Candidate = Widget->mapToGlobal(Widget->rect().center());
		if (Manager.containerOverlay()->dropIndicatorAreaUnderCursor(Candidate)
			== BottomDockWidgetArea)
		{
			Bottom = Candidate;
			break;
		}
	}
	QVERIFY(!Bottom.isNull());
	QCursor::setPos(Bottom);
	sendMouseEvent(SplitTab, QEvent::MouseMove, Bottom,
		Qt::NoButton, Qt::LeftButton);
	sendMouseEvent(SplitTab, QEvent::MouseButtonRelease, Bottom,
		Qt::LeftButton, Qt::NoButton);
	QApplication::processEvents();
	QCOMPARE(Container->dockAreaCount(), 2);
	auto SecondArea = Second->dockAreaWidget();
	QVERIFY(SecondArea != Area);
	auto SecondTab = Second->tabWidget();
	const QPoint Press = SecondTab->mapToGlobal(SecondTab->rect().center());
	sendMouseEvent(SecondTab, QEvent::MouseButtonPress, Press,
		Qt::LeftButton, Qt::LeftButton);
	sendMouseEvent(SecondTab, QEvent::MouseMove,
		Press + QPoint(0, CDockManager::startDragDistance()),
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(SecondTab->dragState(), DraggingFloatingWidget);
	const QPoint Header = CenterMarker
		? Area->mapToGlobal(Area->rect().center())
		: First->tabWidget()->mapToGlobal(QPoint(1, 10));
	if (CenterMarker)
		QCursor::setPos(Header);
	sendMouseEvent(SecondTab, QEvent::MouseMove, Header,
		Qt::NoButton, Qt::LeftButton);
	if (CenterMarker)
	{
		QCOMPARE(Manager.dockAreaOverlay()->visibleDropAreaUnderCursor(Header),
			CenterDockWidgetArea);
	}
	sendMouseEvent(SecondTab, QEvent::MouseButtonRelease, Header,
		Qt::LeftButton, Qt::NoButton);
	QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
	QApplication::processEvents();
	QVERIFY(Floating);
	QCOMPARE(Container->dockAreaCount(), 1);
	QCOMPARE(First->dockAreaWidget(), Second->dockAreaWidget());
	QCOMPARE(Area->dockWidgetsCount(), 2);
	auto Bar = Area->titleBar()->tabBar();
	QCOMPARE(Bar->count(), 2);
	QCOMPARE(Bar->externalTabDragPreviewWidth(), 0);
	QVERIFY(First->tabWidget()->isVisible());
	QVERIFY(SecondTab->isVisible());
	QVERIFY(!First->tabWidget()->geometry().intersects(SecondTab->geometry()));
	Area->setCurrentDockWidget(First);
	QVERIFY(First->isVisible());
	Area->setCurrentDockWidget(Second);
	QVERIFY(Second->isVisible());
}

void TabDragTest::restoreState_restoresFocusedDock()
{
	struct ConfigRestorer
	{
		CDockManager::ConfigFlags Flags = CDockManager::configFlags();
		~ConfigRestorer() { CDockManager::setConfigFlags(Flags); }
	} RestoreConfig;
	CDockManager::setConfigFlag(CDockManager::FocusHighlighting, true);
	CDockManager Manager;
	auto First = makeDockWidget(Manager, "First");
	auto Second = makeDockWidget(Manager, "Second");
	auto Area = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, Area);
	Manager.show();
	QApplication::processEvents();
	Manager.setDockWidgetFocused(First);
	QCOMPARE(Manager.focusedDockWidget(), First);
	const auto State = Manager.saveState();
	Manager.setDockWidgetFocused(Second);
	QCOMPARE(Manager.focusedDockWidget(), Second);
	QVERIFY(Manager.restoreState(State));
	QCOMPARE(Manager.focusedDockWidget(), First);
	QVERIFY(First->property("focused").toBool());
	QVERIFY(!Second->property("focused").toBool());
}

void TabDragTest::inactiveTab_clickActivatesOnlyOnRelease()
{
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("First"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	DockArea->setCurrentDockWidget(First);
	Manager.show();
	QApplication::processEvents();

	auto SecondTab = Second->tabWidget();
	QSignalSpy ClickedSpy(SecondTab, &CDockWidgetTab::clicked);
	QVERIFY(ClickedSpy.isValid());
	QSignalSpy CurrentChangingSpy(DockArea,
		&CDockAreaWidget::currentChanging);
	QVERIFY(CurrentChangingSpy.isValid());
	QSignalSpy CurrentChangedSpy(DockArea,
		&CDockAreaWidget::currentChanged);
	QVERIFY(CurrentChangedSpy.isValid());
	const QPoint PressPos = SecondTab->mapToGlobal(
		SecondTab->rect().center());

	sendMouseEvent(SecondTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	QApplication::processEvents();

	QCOMPARE(ClickedSpy.count(), 0);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);
	QCOMPARE(DockArea->currentDockWidget(), First);
	QVERIFY(!SecondTab->isActiveTab());

	sendMouseEvent(SecondTab, QEvent::MouseButtonRelease, PressPos,
		Qt::LeftButton, Qt::NoButton);
	QApplication::processEvents();

	QCOMPARE(ClickedSpy.count(), 1);
	QCOMPARE(CurrentChangingSpy.count(), 1);
	QCOMPARE(CurrentChangedSpy.count(), 1);
	QCOMPARE(DockArea->currentDockWidget(), Second);
	QVERIFY(SecondTab->isActiveTab());
}


void TabDragTest::inactiveTab_reordersWithoutActivation()
{
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("First"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	DockArea->setCurrentDockWidget(First);
	Manager.show();
	QApplication::processEvents();

	auto FirstTab = First->tabWidget();
	auto SecondTab = Second->tabWidget();
	auto TabBar = DockArea->titleBar()->tabBar();
	QSignalSpy ClickedSpy(SecondTab, &CDockWidgetTab::clicked);
	QVERIFY(ClickedSpy.isValid());
	QSignalSpy TabMovedSpy(TabBar, &CDockAreaTabBar::tabMoved);
	QVERIFY(TabMovedSpy.isValid());
	QSignalSpy CurrentChangingSpy(DockArea,
		&CDockAreaWidget::currentChanging);
	QVERIFY(CurrentChangingSpy.isValid());
	QSignalSpy CurrentChangedSpy(DockArea,
		&CDockAreaWidget::currentChanged);
	QVERIFY(CurrentChangedSpy.isValid());

	const QPoint PressPos = SecondTab->mapToGlobal(
		SecondTab->rect().center());
	const int DragStartLeft = SecondTab->pos().x();
	const int RequiredOverlap = qMax(1, (FirstTab->width() + 2) / 3);
	const int ReorderBoundary = FirstTab->geometry().right()
		- RequiredOverlap + 1;
	const QPoint ReorderPos(
		PressPos.x() + ReorderBoundary - DragStartLeft - 1,
		PressPos.y());

	sendMouseEvent(SecondTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	sendMouseEvent(SecondTab, QEvent::MouseMove, ReorderPos,
		Qt::NoButton, Qt::LeftButton);
	QApplication::processEvents();

	QCOMPARE(SecondTab->dragState(), DraggingTab);
	QCOMPARE(ClickedSpy.count(), 0);
	QCOMPARE(TabMovedSpy.count(), 1);
	QCOMPARE(DockArea->dockWidget(0), Second);
	QCOMPARE(DockArea->dockWidget(1), First);
	QCOMPARE(DockArea->currentDockWidget(), First);
	QCOMPARE(TabBar->currentTab(), FirstTab);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);
	QCOMPARE(FirstTab->pos(), QPoint(0, 0));
	QTRY_COMPARE(FirstTab->pos().x(), SecondTab->width());

	sendMouseEvent(SecondTab, QEvent::MouseButtonRelease, ReorderPos,
		Qt::LeftButton, Qt::NoButton);
	QApplication::processEvents();

	QCOMPARE(SecondTab->dragState(), DraggingInactive);
	QCOMPARE(ClickedSpy.count(), 0);
	QCOMPARE(DockArea->currentDockWidget(), First);
	QCOMPARE(TabBar->currentTab(), FirstTab);
}

void TabDragTest::horizontalDrag_usesOverlapHysteresisAndStaysOnTabRail()
{
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager,
		QStringLiteral("Very Wide Dragged Panel Tab"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto Third = makeDockWidget(Manager, QStringLiteral("Third"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	Manager.addDockWidgetTabToArea(Third, DockArea);
	DockArea->setCurrentDockWidget(First);
	Manager.show();
	QApplication::processEvents();

	auto FirstTab = First->tabWidget();
	auto SecondTab = Second->tabWidget();
	auto ThirdTab = Third->tabWidget();
	auto TabBar = DockArea->titleBar()->tabBar();
	QVERIFY(FirstTab->isVisible());
	QVERIFY(SecondTab->isVisible());
	QVERIFY(ThirdTab->isVisible());
	QSignalSpy TabMovedSpy(TabBar, &CDockAreaTabBar::tabMoved);
	QVERIFY(TabMovedSpy.isValid());
	QSignalSpy CurrentChangingSpy(DockArea,
		&CDockAreaWidget::currentChanging);
	QVERIFY(CurrentChangingSpy.isValid());
	QSignalSpy CurrentChangedSpy(DockArea,
		&CDockAreaWidget::currentChanged);
	QVERIFY(CurrentChangedSpy.isValid());
	WidgetLifecycleCounter FirstLifecycle;
	First->installEventFilter(&FirstLifecycle);

	const QPoint PressPos = FirstTab->mapToGlobal(FirstTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	QApplication::processEvents();
	CurrentChangingSpy.clear();
	CurrentChangedSpy.clear();
	FirstLifecycle.reset();

	const int DragStartLeft = FirstTab->pos().x();
	const int SecondRequiredOverlap = qMax(1,
		(SecondTab->width() + 2) / 3);
	const int SecondBoundary = SecondTab->geometry().left()
		+ SecondRequiredOverlap
		- FirstTab->width();
	const int ThirdRequiredOverlap = qMax(1,
		(ThirdTab->width() + 2) / 3);
	const int ThirdBoundary = ThirdTab->geometry().left()
		+ ThirdRequiredOverlap
		- FirstTab->width();
	auto dragPositionForLeft = [&](int Left)
	{
		return QPoint(PressPos.x() + Left - DragStartLeft, PressPos.y());
	};
	const QPoint BeforeRequiredOverlap = dragPositionForLeft(
		SecondBoundary - 1);
	const QPoint AtRequiredOverlap = dragPositionForLeft(SecondBoundary);
	const QPoint JustPastRequiredOverlap = dragPositionForLeft(
		SecondBoundary + 1);
	const QPoint AtThirdOverlap = dragPositionForLeft(ThirdBoundary);
	const QPoint BackAcrossThird = dragPositionForLeft(ThirdBoundary - 5);
	const QPoint StillBetweenBoundaries = dragPositionForLeft(
		ThirdBoundary - 6);
	const QPoint BackAcrossSecond = dragPositionForLeft(SecondBoundary - 5);
	sendMouseEvent(FirstTab, QEvent::MouseMove, BeforeRequiredOverlap,
		Qt::NoButton, Qt::LeftButton);

	QCOMPARE(FirstTab->dragState(), DraggingTab);
	QCOMPARE(TabMovedSpy.count(), 0);
	QCOMPARE(DockArea->dockWidget(0), First);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);
	QCOMPARE(FirstLifecycle.ParentChanges, 0);
	QCOMPARE(FirstLifecycle.Shows, 0);
	QCOMPARE(FirstLifecycle.Hides, 0);

	sendMouseEvent(FirstTab, QEvent::MouseMove, AtRequiredOverlap,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 1);
	QCOMPARE(TabMovedSpy.at(0).at(0).toInt(), 0);
	QCOMPARE(TabMovedSpy.at(0).at(1).toInt(), 1);
	QCOMPARE(DockArea->dockWidget(1), First);
	QCOMPARE(DockArea->currentDockWidget(), First);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);
	QCOMPARE(FirstLifecycle.ParentChanges, 0);
	QCOMPARE(FirstLifecycle.Shows, 0);
	QCOMPARE(FirstLifecycle.Hides, 0);

	// Small movements around the swap boundary must not immediately undo it.
	sendMouseEvent(FirstTab, QEvent::MouseMove, JustPastRequiredOverlap,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 1);
	sendMouseEvent(FirstTab, QEvent::MouseMove, AtRequiredOverlap,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 1);
	QCOMPARE(DockArea->dockWidget(1), First);

	sendMouseEvent(FirstTab, QEvent::MouseMove, AtThirdOverlap,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 2);
	QCOMPARE(TabMovedSpy.at(1).at(0).toInt(), 1);
	QCOMPARE(TabMovedSpy.at(1).at(1).toInt(), 2);
	QCOMPARE(DockArea->dockWidget(2), First);
	QCOMPARE(DockArea->currentDockWidget(), First);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);
	QCOMPARE(FirstLifecycle.ParentChanges, 0);
	QCOMPARE(FirstLifecycle.Shows, 0);
	QCOMPARE(FirstLifecycle.Hides, 0);
	QCOMPARE(FirstTab->dragState(), DraggingTab);

	sendMouseEvent(FirstTab, QEvent::MouseMove, BackAcrossThird,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 3);
	QCOMPARE(TabMovedSpy.at(2).at(0).toInt(), 2);
	QCOMPARE(TabMovedSpy.at(2).at(1).toInt(), 1);
	QCOMPARE(DockArea->dockWidget(1), First);
	QCOMPARE(FirstTab->dragState(), DraggingTab);

	// The next neighbor has its own boundary; another pixel cannot move it too.
	sendMouseEvent(FirstTab, QEvent::MouseMove, StillBetweenBoundaries,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 3);
	QCOMPARE(DockArea->dockWidget(1), First);

	sendMouseEvent(FirstTab, QEvent::MouseMove, BackAcrossSecond,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 4);
	QCOMPARE(TabMovedSpy.at(3).at(0).toInt(), 1);
	QCOMPARE(TabMovedSpy.at(3).at(1).toInt(), 0);
	QCOMPARE(DockArea->dockWidget(0), First);
	QCOMPARE(FirstTab->dragState(), DraggingTab);

	// Releasing between slots must seat the tab back in its layout position.
	sendMouseEvent(FirstTab, QEvent::MouseMove, BeforeRequiredOverlap,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 4);
	sendMouseEvent(FirstTab, QEvent::MouseButtonRelease, BeforeRequiredOverlap,
		Qt::LeftButton, Qt::NoButton);
	QCOMPARE(FirstTab->dragState(), DraggingInactive);
	QCOMPARE(FirstTab->pos(), QPoint(0, 0));
}


void TabDragTest::externalPreview_preservesCurrentTab_data()
{
	QTest::addColumn<int>("CurrentIndex");
	QTest::addColumn<int>("InsertionIndex");
	for (int CurrentIndex = 0; CurrentIndex < 3; ++CurrentIndex)
	{
		for (int InsertionIndex = 0; InsertionIndex <= 3; ++InsertionIndex)
		{
			const QByteArray Name = QByteArray("current-")
				+ QByteArray::number(CurrentIndex) + "-insert-"
				+ QByteArray::number(InsertionIndex);
			QTest::newRow(Name.constData()) << CurrentIndex << InsertionIndex;
		}
	}
}


void TabDragTest::externalPreview_preservesCurrentTab()
{
	QFETCH(int, CurrentIndex);
	QFETCH(int, InsertionIndex);
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("First"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto Third = makeDockWidget(Manager, QStringLiteral("Third"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	Manager.addDockWidgetTabToArea(Third, DockArea);
	DockArea->setCurrentIndex(CurrentIndex);
	Manager.show();
	QApplication::processEvents();

	auto TabBar = DockArea->titleBar()->tabBar();
	auto CurrentDockWidget = DockArea->dockWidget(CurrentIndex);
	auto CurrentTab = CurrentDockWidget->tabWidget();
	QCOMPARE(TabBar->currentTab(), CurrentTab);
	QSignalSpy CurrentChangingSpy(DockArea, &CDockAreaWidget::currentChanging);
	QVERIFY(CurrentChangingSpy.isValid());
	QSignalSpy CurrentChangedSpy(DockArea, &CDockAreaWidget::currentChanged);
	QVERIFY(CurrentChangedSpy.isValid());

	const int PreviewWidth = 80;
	auto BoundaryTab = TabBar->tab(qMin(InsertionIndex, TabBar->count() - 1));
	const int BoundaryCenter = BoundaryTab->mapToGlobal(
		BoundaryTab->rect().center()).x();
	const int DraggedLeft = BoundaryCenter - PreviewWidth / 2
		+ (InsertionIndex == TabBar->count() ? 1 : -1);
	QCOMPARE(TabBar->previewExternalTabDrag(DraggedLeft, PreviewWidth, 0),
		InsertionIndex);
	QCOMPARE(TabBar->count(), 3);
	QCOMPARE(TabBar->currentIndex(), CurrentIndex);
	QCOMPARE(TabBar->currentTab(), CurrentTab);
	QCOMPARE(TabBar->tab(CurrentIndex), CurrentTab);
	QCOMPARE(DockArea->currentDockWidget(), CurrentDockWidget);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);

	TabBar->clearExternalTabDragPreview();
	QCOMPARE(TabBar->count(), 3);
	QCOMPARE(TabBar->currentIndex(), CurrentIndex);
	QCOMPARE(TabBar->currentTab(), CurrentTab);
	QCOMPARE(DockArea->currentDockWidget(), CurrentDockWidget);
	QCOMPARE(CurrentChangingSpy.count(), 0);
	QCOMPARE(CurrentChangedSpy.count(), 0);
}


void TabDragTest::externalPreview_shiftsTabsWithoutChangingPanelState()
{
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("First"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto Third = makeDockWidget(Manager, QStringLiteral("Third"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	Manager.addDockWidgetTabToArea(Third, DockArea);
	DockArea->setCurrentDockWidget(Second);
	auto HeaderControl = new QLabel(QStringLiteral("Zoom"));
	DockArea->titleBar()->insertWidget(1, HeaderControl);
	Manager.show();
	QApplication::processEvents();

	auto TabBar = DockArea->titleBar()->tabBar();
	auto FirstTab = First->tabWidget();
	auto SecondTab = Second->tabWidget();
	auto ThirdTab = Third->tabWidget();
	const QPoint FirstPosition = FirstTab->pos();
	const QPoint SecondPosition = SecondTab->pos();
	const QPoint ThirdPosition = ThirdTab->pos();
	const QPoint ControlPosition = HeaderControl->mapToGlobal(QPoint());
	QSignalSpy TabMovedSpy(TabBar, &CDockAreaTabBar::tabMoved);
	QVERIFY(TabMovedSpy.isValid());
	QSignalSpy ExternalPreviewSpy(
		TabBar, &CDockAreaTabBar::externalTabDragPreviewChanged);
	QVERIFY(ExternalPreviewSpy.isValid());

	const int PreviewWidth = 80;
	const int FirstRequiredOverlap = qMax(1,
		(FirstTab->width() + 2) / 3);
	const int SecondRequiredOverlap = qMax(1,
		(SecondTab->width() + 2) / 3);
	const int ThirdRequiredOverlap = qMax(1,
		(ThirdTab->width() + 2) / 3);
	const int FirstBoundary = FirstTab->mapToGlobal(QPoint()).x()
		+ FirstRequiredOverlap;
	const int SecondBoundary = SecondTab->mapToGlobal(QPoint()).x()
		+ SecondRequiredOverlap;
	const int ThirdBoundary = ThirdTab->mapToGlobal(QPoint()).x()
		+ ThirdRequiredOverlap;
	const int InitialDraggedLeft = FirstTab->mapToGlobal(QPoint()).x()
		- PreviewWidth / 2;
	QCOMPARE(TabBar->previewExternalTabDrag(InitialDraggedLeft,
		PreviewWidth, 0), 0);
	QCOMPARE(FirstTab->pos(), FirstPosition);
	QTRY_COMPARE(FirstTab->pos(),
		FirstPosition + QPoint(PreviewWidth, 0));
	QTRY_COMPARE(SecondTab->pos(),
		SecondPosition + QPoint(PreviewWidth, 0));
	QTRY_COMPARE(ThirdTab->pos(),
		ThirdPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(TabBar->horizontalScrollBar()->value(), 0);
	QCOMPARE(ExternalPreviewSpy.count(), 1);
	QCOMPARE(ExternalPreviewSpy.first().first().toInt(), PreviewWidth);

	QCOMPARE(TabBar->previewExternalTabDrag(
		FirstBoundary, PreviewWidth, 1), 1);
	QTRY_COMPARE(FirstTab->pos(), FirstPosition);
	QCOMPARE(SecondTab->pos(), SecondPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(ThirdTab->pos(), ThirdPosition + QPoint(PreviewWidth, 0));

	QCOMPARE(TabBar->previewExternalTabDrag(
		SecondBoundary, PreviewWidth, 1), 2);
	QCOMPARE(FirstTab->pos(), FirstPosition);
	QTRY_COMPARE(SecondTab->pos(), SecondPosition);
	QCOMPARE(ThirdTab->pos(), ThirdPosition + QPoint(PreviewWidth, 0));

	QCOMPARE(TabBar->previewExternalTabDrag(
		ThirdBoundary, PreviewWidth, 1), 3);
	QCOMPARE(FirstTab->pos(), FirstPosition);
	QCOMPARE(SecondTab->pos(), SecondPosition);
	QTRY_COMPARE(ThirdTab->pos(), ThirdPosition);

	// Reversing direction requires a small retreat, then restores one sibling
	// per crossed boundary rather than moving the remaining tabs as a unit.
	QCOMPARE(TabBar->previewExternalTabDrag(
		ThirdBoundary - 5, PreviewWidth, -1), 2);
	QTRY_COMPARE(ThirdTab->pos(),
		ThirdPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(TabBar->previewExternalTabDrag(
		SecondBoundary - 5, PreviewWidth, -1), 1);
	QTRY_COMPARE(SecondTab->pos(),
		SecondPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(ThirdTab->pos(), ThirdPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(TabBar->previewExternalTabDrag(
		FirstBoundary - 5, PreviewWidth, -1), 0);
	QTRY_COMPARE(FirstTab->pos(),
		FirstPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(SecondTab->pos(), SecondPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(ThirdTab->pos(), ThirdPosition + QPoint(PreviewWidth, 0));
	QCOMPARE(ExternalPreviewSpy.count(), 1);

	QCOMPARE(DockArea->dockWidget(0), First);
	QCOMPARE(DockArea->dockWidget(1), Second);
	QCOMPARE(DockArea->dockWidget(2), Third);
	QCOMPARE(DockArea->currentDockWidget(), Second);
	QCOMPARE(TabMovedSpy.count(), 0);
	QCOMPARE(HeaderControl->mapToGlobal(QPoint()),
		ControlPosition + QPoint(PreviewWidth, 0));

	TabBar->clearExternalTabDragPreview();
	QCOMPARE(FirstTab->pos(), FirstPosition);
	QCOMPARE(SecondTab->pos(), SecondPosition);
	QCOMPARE(ThirdTab->pos(), ThirdPosition);
	QCOMPARE(HeaderControl->mapToGlobal(QPoint()), ControlPosition);
	QCOMPARE(ExternalPreviewSpy.count(), 2);
	QCOMPARE(ExternalPreviewSpy.last().first().toInt(), 0);
}


void TabDragTest::externalPreview_rapidReversalRetargetsInFlightSlide()
{
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("First"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	Manager.show();
	QApplication::processEvents();

	auto TabBar = DockArea->titleBar()->tabBar();
	auto FirstTab = First->tabWidget();
	const int FirstStartX = FirstTab->x();
	const int PreviewWidth = 100;
	const int FirstRequiredOverlap = qMax(1,
		(FirstTab->width() + 2) / 3);
	const int FirstBoundary = FirstTab->mapToGlobal(QPoint()).x()
		+ FirstRequiredOverlap;
	const int InitialDraggedLeft = FirstTab->mapToGlobal(QPoint()).x()
		- PreviewWidth / 2;

	QCOMPARE(TabBar->previewExternalTabDrag(
		InitialDraggedLeft, PreviewWidth, 0), 0);
	QCOMPARE(FirstTab->x(), FirstStartX);

	QCOMPARE(TabBar->previewExternalTabDrag(
		FirstBoundary, PreviewWidth, 1), 1);
	QCOMPARE(FirstTab->x(), FirstStartX);
	QTRY_COMPARE(FirstTab->x(), FirstStartX);

	QCOMPARE(TabBar->previewExternalTabDrag(
		FirstBoundary - 5, PreviewWidth, -1), 0);
	QCOMPARE(FirstTab->x(), FirstStartX);
	QTRY_COMPARE(FirstTab->x(), FirstStartX + PreviewWidth);

	TabBar->clearExternalTabDragPreview();
}


void TabDragTest::externalPreview_tabRemovalCancelsInFlightSlides()
{
	CDockManager Manager;
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("First"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	Manager.show();
	QApplication::processEvents();

	auto TabBar = DockArea->titleBar()->tabBar();
	auto FirstTab = First->tabWidget();
	const int PreviewWidth = 100;
	const int InitialDraggedLeft = FirstTab->mapToGlobal(QPoint()).x()
		- PreviewWidth / 2;
	QCOMPARE(TabBar->previewExternalTabDrag(
		InitialDraggedLeft, PreviewWidth, 0), 0);
	QCOMPARE(FirstTab->x(), 0);

	Manager.removeDockWidget(First);
	QApplication::processEvents();
	QCOMPARE(TabBar->count(), 1);
	QCOMPARE(TabBar->externalTabDragPreviewWidth(), 0);
	QCOMPARE(TabBar->tab(0), Second->tabWidget());
	QCOMPARE(DockArea->currentDockWidget(), Second);
	QVERIFY(tabSlidesSettled(TabBar));
	QTRY_COMPARE(Second->tabWidget()->pos(), QPoint());
	// Drain deferred animation deletion and confirm the survivor stays seated.
	QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
	QApplication::processEvents();
	QVERIFY(TabBar->findChildren<QVariantAnimation*>().isEmpty());
	QCOMPARE(Second->tabWidget()->pos(), QPoint());
}


void TabDragTest::externalPreview_wideSlotKeepsDestinationTabVisible()
{
	CDockManager Manager;
	Manager.resize(520, 360);
	auto Destination = makeDockWidget(Manager,
		QStringLiteral("Destination"));
	auto DestinationSecond = makeDockWidget(Manager,
		QStringLiteral("Destination Two"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, Destination);
	Manager.addDockWidgetTabToArea(DestinationSecond, DockArea);
	Manager.show();
	QApplication::processEvents();

	auto TabBar = DockArea->titleBar()->tabBar();
	TabBar->setFixedWidth(160);
	QApplication::processEvents();
	auto DestinationTab = Destination->tabWidget();
	const QPoint DestinationPosition = DestinationTab->pos();
	const int DestinationViewportLeft = DestinationTab->mapTo(
		TabBar->viewport(), QPoint()).x();
	const int OriginalScroll = TabBar->horizontalScrollBar()->value();
	const int PreviewWidth = 240;

	const int BeforeDestinationBoundary =
		DestinationTab->mapToGlobal(QPoint()).x() - PreviewWidth / 2;
	QCOMPARE(TabBar->previewExternalTabDrag(
		BeforeDestinationBoundary, PreviewWidth, 0), 0);
	QTRY_COMPARE(DestinationTab->pos(),
		DestinationPosition + QPoint(PreviewWidth, 0));
	QVERIFY(TabBar->horizontalScrollBar()->value() > OriginalScroll);
	const QRect DestinationViewportRect(
		DestinationTab->mapTo(TabBar->viewport(), QPoint()),
		DestinationTab->size());
	QVERIFY(DestinationViewportRect.intersects(TabBar->viewport()->rect()));
	QVERIFY(DestinationViewportRect.left() > DestinationViewportLeft);
	QVERIFY(DestinationViewportRect.intersected(
		TabBar->viewport()->rect()).width() >= 48);

	TabBar->clearExternalTabDragPreview();
	QCOMPARE(DestinationTab->pos(), DestinationPosition);
	QCOMPARE(TabBar->horizontalScrollBar()->value(), OriginalScroll);
}


void TabDragTest::floatingDrag_invalidatedGestureCancels_data()
{
	QTest::addColumn<QString>("Invalidation");
	for (const char* Case : {"preview-destroyed", "source-dock-destroyed",
		"source-area-destroyed", "destination-rejected"})
	{
		QTest::newRow(Case) << QString::fromLatin1(Case);
	}
}

void TabDragTest::floatingDrag_invalidatedGestureCancels()
{
	QFETCH(QString, Invalidation);
	CDockManager Manager;
	Manager.resize(1000, 600);
	QPointer<CDockWidget> Source = makeDockWidget(Manager, "Source");
	QPointer<CDockAreaWidget> SourceArea =
		Manager.addDockWidget(CenterDockWidgetArea, Source);
	if (Invalidation != "source-area-destroyed")
	{
		Manager.addDockWidgetTabToArea(
			makeDockWidget(Manager, "Source sibling"), SourceArea);
	}
	auto Target = makeDockWidget(Manager, "Target");
	auto TargetArea = Manager.addDockWidget(RightDockWidgetArea,
		Target, SourceArea);
	Manager.addDockWidgetTabToArea(
		makeDockWidget(Manager, "Target sibling"), TargetArea);
	SourceArea->setCurrentDockWidget(Source);
	Manager.show();
	QApplication::processEvents();
	QPointer<CDockWidgetTab> SourceTab = Source->tabWidget();
	const QPoint Press = SourceTab->mapToGlobal(SourceTab->rect().center());
	sendMouseEvent(SourceTab, QEvent::MouseButtonPress, Press,
		Qt::LeftButton, Qt::LeftButton);
	sendMouseEvent(SourceTab, QEvent::MouseMove,
		Press + QPoint(0, CDockManager::startDragDistance()),
		Qt::NoButton, Qt::LeftButton);
	QPointer<CFloatingDragPreview> Preview =
		Manager.findChild<CFloatingDragPreview*>();
	QVERIFY(Preview);
	QCOMPARE(SourceTab->dragState(), DraggingFloatingWidget);
	auto TargetBar = TargetArea->titleBar()->tabBar();
	const QPoint Header = Target->tabWidget()->mapToGlobal(QPoint(1, 10));
	sendMouseEvent(SourceTab, QEvent::MouseMove, Header,
		Qt::NoButton, Qt::LeftButton);
	QVERIFY(TargetBar->externalTabDragPreviewWidth() > 0);

	if (Invalidation == "preview-destroyed")
	{
		delete Preview.data();
		QCOMPARE(SourceTab->dragState(), DraggingInactive);
		sendMouseEvent(SourceTab, QEvent::MouseMove, Header,
			Qt::NoButton, Qt::LeftButton);
		sendMouseEvent(SourceTab, QEvent::MouseButtonRelease, Header,
			Qt::LeftButton, Qt::NoButton);
	}
	else if (Invalidation == "destination-rejected")
	{
		// No intervening move: acceptance must be checked again on release.
		TargetArea->setAllowedAreas(OuterDockAreas);
		sendMouseEvent(SourceTab, QEvent::MouseButtonRelease, Header,
			Qt::LeftButton, Qt::NoButton);
		QCOMPARE(SourceTab->dragState(), DraggingInactive);
	}
	else
	{
		Manager.removeDockWidget(Source);
		if (Invalidation == "source-dock-destroyed")
		{
			delete Source.data();
			QVERIFY(!SourceTab);
		}
		else
		{
			QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
			QVERIFY(!SourceArea);
			if (Preview)
				Preview->moveFloating(Header);
		}
		if (Preview)
			QTest::keyClick(Preview, Qt::Key_Escape);
	}
	QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
	QVERIFY(!Preview);
	QCOMPARE(TargetBar->externalTabDragPreviewWidth(), 0);
	QVERIFY(tabSlidesSettled(TargetBar));
	QVERIFY(!anyDockOverlayVisible(Manager));
	QCOMPARE(TargetArea->dockWidgetsCount(), 2);
	if (Source && SourceArea)
		QCOMPARE(Source->dockAreaWidget(), SourceArea.data());
}

void TabDragTest::floatingDrag_reenteringSourceHeaderResumesTabReorder_data()
{
	QTest::addColumn<bool>("OverlaysEnabled");
	QTest::newRow("overlays-enabled") << true;
	QTest::newRow("overlays-disabled") << false;
}


void TabDragTest::floatingDrag_reenteringSourceHeaderResumesTabReorder()
{
	QFETCH(bool, OverlaysEnabled);
	CDockManager Manager;
	Manager.setDropOverlaysEnabled(OverlaysEnabled);
	Manager.resize(720, 450);
	auto First = makeDockWidget(Manager, QStringLiteral("Agent Workspace"));
	auto Second = makeDockWidget(Manager, QStringLiteral("Second"));
	auto Third = makeDockWidget(Manager, QStringLiteral("Third"));
	auto DockArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(Second, DockArea);
	Manager.addDockWidgetTabToArea(Third, DockArea);
	DockArea->setCurrentDockWidget(First);
	Manager.show();
	QApplication::processEvents();

	auto FirstTab = First->tabWidget();
	auto ThirdTab = Third->tabWidget();
	auto TabBar = DockArea->titleBar()->tabBar();
	QSignalSpy TabMovedSpy(TabBar, &CDockAreaTabBar::tabMoved);
	QVERIFY(TabMovedSpy.isValid());
	WidgetLifecycleCounter FirstLifecycle;
	First->installEventFilter(&FirstLifecycle);

	const QPoint PressPos = FirstTab->mapToGlobal(FirstTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	QApplication::processEvents();
	FirstLifecycle.reset();

	const QPoint UndockPos = PressPos
		+ QPoint(0, CDockManager::startDragDistance());
	sendMouseEvent(FirstTab, QEvent::MouseMove, UndockPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(FirstTab->dragState(), DraggingFloatingWidget);

	const QPoint HeaderPos = ThirdTab->mapToGlobal(ThirdTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseMove, HeaderPos,
		Qt::NoButton, Qt::LeftButton);

	QCOMPARE(FirstTab->dragState(), DraggingTab);
	QCOMPARE(First->dockAreaWidget(), DockArea);
	QCOMPARE(DockArea->currentDockWidget(), First);
	QCOMPARE(TabMovedSpy.count(), 1);
	QCOMPARE(DockArea->dockWidget(1), First);
	QVERIFY(!anyDockOverlayVisible(Manager));
	QCOMPARE(FirstLifecycle.ParentChanges, 0);
	QCOMPARE(FirstLifecycle.Shows, 0);
	QCOMPARE(FirstLifecycle.Hides, 0);

	const QPoint ContinueRight = HeaderPos + QPoint(1, 0);
	sendMouseEvent(FirstTab, QEvent::MouseMove, ContinueRight,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TabMovedSpy.count(), 2);
	QCOMPARE(DockArea->dockWidget(2), First);
	QCOMPARE(FirstLifecycle.ParentChanges, 0);
	QCOMPARE(FirstLifecycle.Shows, 0);
	QCOMPARE(FirstLifecycle.Hides, 0);

	sendMouseEvent(FirstTab, QEvent::MouseButtonRelease, ContinueRight,
		Qt::LeftButton, Qt::NoButton);
	QCOMPARE(FirstTab->dragState(), DraggingInactive);
}


void TabDragTest::floatingDrag_overlaysDisabledIgnoresAnotherHeader()
{
	CDockManager Manager;
	Manager.resize(900, 500);
	auto First = makeDockWidget(Manager, QStringLiteral("Agent Workspace"));
	auto SourceSibling = makeDockWidget(Manager, QStringLiteral("Source"));
	auto TargetSibling = makeDockWidget(Manager, QStringLiteral("Target"));
	auto SourceArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(SourceSibling, SourceArea);
	auto TargetArea = Manager.addDockWidget(RightDockWidgetArea,
		TargetSibling, SourceArea);
	Manager.show();
	QApplication::processEvents();
	Manager.setDropOverlaysEnabled(false);

	auto FirstTab = First->tabWidget();
	auto TargetTab = TargetSibling->tabWidget();
	auto TargetTabBar = TargetArea->titleBar()->tabBar();

	const QPoint PressPos = FirstTab->mapToGlobal(FirstTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	QApplication::processEvents();
	const QPoint UndockPos = PressPos
		+ QPoint(0, CDockManager::startDragDistance());
	sendMouseEvent(FirstTab, QEvent::MouseMove, UndockPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(FirstTab->dragState(), DraggingFloatingWidget);

	const QPoint TargetHeaderPos =
		TargetTab->mapToGlobal(TargetTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseMove, TargetHeaderPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(FirstTab->dragState(), DraggingFloatingWidget);
	QCOMPARE(TargetTabBar->externalTabDragPreviewWidth(), 0);
	QVERIFY(!anyDockOverlayVisible(Manager));

	sendMouseEvent(FirstTab, QEvent::MouseButtonRelease, TargetHeaderPos,
		Qt::LeftButton, Qt::NoButton);
	QCOMPARE(FirstTab->dragState(), DraggingInactive);
	QVERIFY(First->dockAreaWidget() != TargetArea);
	QCOMPARE(TargetArea->dockWidgetsCount(), 1);
}


void TabDragTest::floatingDrag_enteringAnotherHeaderPreviewsUntilRelease()
{
	CDockManager Manager;
	Manager.resize(900, 500);
	auto First = makeDockWidget(Manager, QStringLiteral("Agent Workspace"));
	auto SourceSibling = makeDockWidget(Manager, QStringLiteral("Source"));
	auto TargetSibling = makeDockWidget(Manager, QStringLiteral("Target"));
	auto TargetSecond = makeDockWidget(Manager, QStringLiteral("Target Two"));
	auto SourceArea = Manager.addDockWidget(CenterDockWidgetArea, First);
	Manager.addDockWidgetTabToArea(SourceSibling, SourceArea);
	SourceArea->setCurrentDockWidget(SourceSibling);
	auto TargetArea = Manager.addDockWidget(RightDockWidgetArea,
		TargetSibling, SourceArea);
	Manager.addDockWidgetTabToArea(TargetSecond, TargetArea);
	TargetArea->setCurrentDockWidget(TargetSibling);
	Manager.show();
	QApplication::processEvents();

	auto FirstTab = First->tabWidget();
	auto TargetTab = TargetSibling->tabWidget();
	auto TargetSecondTab = TargetSecond->tabWidget();
	auto TargetTabBar = TargetArea->titleBar()->tabBar();
	const QPoint TargetPosition = TargetTab->pos();
	const QPoint TargetSecondPosition = TargetSecondTab->pos();
	const int TargetViewportLeft = TargetTab->mapTo(
		TargetTabBar->viewport(), QPoint()).x();
	QSignalSpy TabMovedSpy(TargetTabBar, &CDockAreaTabBar::tabMoved);
	QVERIFY(TabMovedSpy.isValid());
	WidgetLifecycleCounter FirstLifecycle;
	First->installEventFilter(&FirstLifecycle);

	const QPoint PressPos = FirstTab->mapToGlobal(FirstTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	QApplication::processEvents();
	FirstLifecycle.reset();
	const QPoint UndockPos = PressPos
		+ QPoint(0, CDockManager::startDragDistance());
	sendMouseEvent(FirstTab, QEvent::MouseMove, UndockPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(FirstTab->dragState(), DraggingFloatingWidget);

	const QPoint SourceContentPos = SourceArea->mapToGlobal(
		SourceArea->contentAreaGeometry().center());
	sendMouseEvent(FirstTab, QEvent::MouseMove, SourceContentPos,
		Qt::NoButton, Qt::LeftButton);
	QVERIFY(anyDockOverlayVisible(Manager));
	const int InsertionWidth = FirstTab->width();

	const QPoint TargetHeaderPos = TargetTab->mapToGlobal(
		QPoint(1, TargetTab->rect().center().y()));
	sendMouseEvent(FirstTab, QEvent::MouseMove, TargetHeaderPos,
		Qt::NoButton, Qt::LeftButton);
	QApplication::processEvents();

	// Entering a foreign header is preview-only. Neither panel area changes
	// until release, and the large panel preview collapses to the tab ghost.
	QCOMPARE(FirstTab->dragState(), DraggingFloatingWidget);
	QCOMPARE(First->dockAreaWidget(), SourceArea);
	QCOMPARE(SourceArea->currentDockWidget(), SourceSibling);
	QCOMPARE(TargetArea->currentDockWidget(), TargetSibling);
	QCOMPARE(TargetArea->dockWidgetsCount(), 2);
	auto Preview = Manager.findChild<CFloatingDragPreview*>();
	QVERIFY(Preview);
	QCOMPARE(Preview->height(), FirstTab->height());
	QCOMPARE(Preview->width(), FirstTab->width());
	QTRY_COMPARE(TargetTab->pos(),
		TargetPosition + QPoint(InsertionWidth, 0));
	QTRY_COMPARE(TargetSecondTab->pos(),
		TargetSecondPosition + QPoint(InsertionWidth, 0));
	const QRect TargetViewportRect(
		TargetTab->mapTo(TargetTabBar->viewport(), QPoint()),
		TargetTab->size());
	QVERIFY(TargetViewportRect.intersects(TargetTabBar->viewport()->rect()));
	QVERIFY(TargetViewportRect.left() > TargetViewportLeft);
	QVERIFY(anyDockOverlayVisible(Manager));
	QVERIFY(anyOutlineOnlyDockOverlayVisible(Manager));
	QCOMPARE(TabMovedSpy.count(), 0);
	QCOMPARE(FirstLifecycle.ParentChanges, 0);
	QCOMPARE(FirstLifecycle.Shows, 0);
	QCOMPARE(FirstLifecycle.Hides, 0);

	const QPoint AfterTargetHeaderPos =
		TargetTab->mapToGlobal(TargetTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseMove, AfterTargetHeaderPos,
		Qt::NoButton, Qt::LeftButton);
	QTRY_COMPARE(TargetTab->pos(), TargetPosition);
	QCOMPARE(TargetSecondTab->pos(),
		TargetSecondPosition + QPoint(InsertionWidth, 0));

	const QPoint AfterTargetSecondHeaderPos =
		TargetSecondTab->mapToGlobal(TargetSecondTab->rect().center());
	sendMouseEvent(FirstTab, QEvent::MouseMove, AfterTargetSecondHeaderPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TargetTab->pos(), TargetPosition);
	QTRY_COMPARE(TargetSecondTab->pos(), TargetSecondPosition);

	// Crossing back over the second boundary moves only that tab out of the
	// prospective insertion slot.
	const QPoint BetweenTargetHeaders = TargetTab->mapToGlobal(
		QPoint(1, TargetTab->rect().center().y()));
	sendMouseEvent(FirstTab, QEvent::MouseMove, BetweenTargetHeaders,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(TargetTab->pos(), TargetPosition);
	QTRY_COMPARE(TargetSecondTab->pos(),
		TargetSecondPosition + QPoint(InsertionWidth, 0));
	QCOMPARE(TabMovedSpy.count(), 0);

	sendMouseEvent(FirstTab, QEvent::MouseButtonRelease, BetweenTargetHeaders,
		Qt::LeftButton, Qt::NoButton);
	QCOMPARE(FirstTab->dragState(), DraggingInactive);
	QCOMPARE(First->dockAreaWidget(), TargetArea);
	QCOMPARE(TargetArea->currentDockWidget(), First);
	QCOMPARE(TargetArea->dockWidget(0), TargetSibling);
	QCOMPARE(TargetArea->dockWidget(1), First);
	QCOMPARE(TargetArea->dockWidget(2), TargetSecond);
	QCOMPARE(TargetTabBar->externalTabDragPreviewWidth(), 0);
	QVERIFY(tabSlidesSettled(TargetTabBar));
	QTRY_COMPARE(TargetSecondTab->pos(),
		FirstTab->pos() + QPoint(FirstTab->width(), 0));
}


void TabDragTest::floatingDrag_singleTabSourceUsesLiveTabSnapshot_data()
{
	QTest::addColumn<bool>("FloatingSource");
	QTest::newRow("docked") << false;
	QTest::newRow("floating") << true;
}


void TabDragTest::floatingDrag_singleTabSourceUsesLiveTabSnapshot()
{
	QFETCH(bool, FloatingSource);
	struct ConfigRestorer
	{
		CDockManager::ConfigFlags Flags = CDockManager::configFlags();
		~ConfigRestorer() { CDockManager::setConfigFlags(Flags); }
	} RestoreConfig;
	CDockManager::setConfigFlag(CDockManager::AlwaysShowTabs, true);
	CDockManager Manager;
	Manager.resize(1000, 500);
	auto Source = makeDockWidget(Manager, QStringLiteral("Render Graph"));
	auto Target = makeDockWidget(Manager, QStringLiteral("Target"));
	auto TargetSecond = makeDockWidget(Manager, QStringLiteral("Target Two"));
	auto SourceArea = Manager.addDockWidget(CenterDockWidgetArea, Source);
	auto TargetArea = Manager.addDockWidget(RightDockWidgetArea,
		Target, SourceArea);
	Manager.addDockWidgetTabToArea(TargetSecond, TargetArea);
	TargetArea->setCurrentDockWidget(Target);
	QPointer<CFloatingDockContainer> SourceWindow;
	if (FloatingSource)
	{
		Source->setFloating();
		SourceArea = Source->dockAreaWidget();
		SourceWindow = Source->dockContainer()->floatingWidget();
		QVERIFY(SourceWindow);
		SourceWindow->resize(500, 400);
		SourceWindow->move(1100, 100);
	}
	Manager.show();
	QApplication::processEvents();

	auto SourceTab = Source->tabWidget();
	auto TargetTab = Target->tabWidget();
	auto TargetSecondTab = TargetSecond->tabWidget();
	auto TargetTabBar = TargetArea->titleBar()->tabBar();
	QCOMPARE(SourceArea->dockWidgetsCount(), 1);
	const int SourceTitleBarWidth = SourceArea->titleBar()->width();
	const QPoint TargetPosition = TargetTab->pos();
	const QPoint TargetSecondPosition = TargetSecondTab->pos();

	const QPoint PressPos = SourceTab->mapToGlobal(
		SourceTab->rect().center());
	sendMouseEvent(SourceTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);

	// Models a Wizard tab exposing an expanded subtab section after mouse-down
	// but before the vertical detach threshold. The drag snapshot must use the
	// live presentation even though mouse-down no longer activates the panel.
	const int ExpandedTabWidth = 260;
	SourceTab->setFixedWidth(ExpandedTabWidth);
	if (SourceTab->parentWidget() && SourceTab->parentWidget()->layout())
	{
		SourceTab->parentWidget()->layout()->activate();
	}
	QApplication::processEvents();
	QCOMPARE(SourceTab->width(), ExpandedTabWidth);
	QVERIFY(SourceTitleBarWidth > ExpandedTabWidth);

	const QPoint UndockPos = PressPos
		+ QPoint(0, CDockManager::startDragDistance());
	sendMouseEvent(SourceTab, QEvent::MouseMove, UndockPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(SourceTab->dragState(), DraggingFloatingWidget);

	const QPoint TargetHeaderPos = TargetTab->mapToGlobal(
		QPoint(1, TargetTab->rect().center().y()));
	sendMouseEvent(SourceTab, QEvent::MouseMove, TargetHeaderPos,
		Qt::NoButton, Qt::LeftButton);
	QApplication::processEvents();

	auto Preview = Manager.findChild<CFloatingDragPreview*>();
	QVERIFY(Preview);
	QCOMPARE(Preview->width(), ExpandedTabWidth);
	QCOMPARE(Preview->height(), SourceTab->height());
	QVERIFY(Preview->width() < SourceTitleBarWidth);
	QCOMPARE(TargetTabBar->externalTabDragPreviewWidth(),
		ExpandedTabWidth);
	QCOMPARE(TargetTab->pos(), TargetPosition);
	QTRY_COMPARE(TargetSecondTab->pos(),
		TargetSecondPosition + QPoint(ExpandedTabWidth, 0));

	sendMouseEvent(SourceTab, QEvent::MouseButtonRelease, TargetHeaderPos,
		Qt::LeftButton, Qt::NoButton);
	QCOMPARE(SourceTab->dragState(), DraggingInactive);
	QCOMPARE(Source->dockAreaWidget(), TargetArea);
	QCOMPARE(TargetArea->currentDockWidget(), Source);
	QCOMPARE(TargetArea->dockWidgetsCount(), 3);
	QCOMPARE(TargetArea->dockWidget(0), Target);
	QCOMPARE(TargetArea->dockWidget(1), Source);
	QCOMPARE(TargetArea->dockWidget(2), TargetSecond);
	QCOMPARE(TargetTabBar->externalTabDragPreviewWidth(), 0);
	QVERIFY(tabSlidesSettled(TargetTabBar));
	if (FloatingSource)
	{
		// Redocking the last tab must retire the empty source window without
		// invalidating the moved dock or its live tab.
		QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
		QVERIFY(SourceWindow.isNull());
		QCOMPARE(Source->dockAreaWidget(), TargetArea);
		QCOMPARE(Source->tabWidget(), SourceTab);
	}
}


void TabDragTest::floatingDrag_inactiveTabUsesVisibleSourceAreaSize()
{
	CDockManager Manager;
	Manager.resize(1000, 500);
	auto Active = makeDockWidget(Manager, QStringLiteral("Active"));
	auto Source = makeDockWidget(Manager, QStringLiteral("Render Graph"));
	auto Target = makeDockWidget(Manager, QStringLiteral("Target"));
	auto SourceArea = Manager.addDockWidget(CenterDockWidgetArea, Active);
	Manager.addDockWidgetTabToArea(Source, SourceArea);
	SourceArea->setCurrentDockWidget(Active);
	auto TargetArea = Manager.addDockWidget(RightDockWidgetArea,
		Target, SourceArea);
	Manager.show();
	QApplication::processEvents();

	// An inactive dock widget can carry a construction default or the geometry
	// from its last activation because QtADS removes it from the area layout.
	// The panel silhouette must instead represent the visible source slot.
	Source->resize(80, 60);
	const QSize SourceAreaSize = SourceArea->contentAreaGeometry().size();
	QVERIFY(!SourceAreaSize.isEmpty());
	QVERIFY(SourceAreaSize != Source->size());

	auto SourceTab = Source->tabWidget();
	const QPoint PressPos = SourceTab->mapToGlobal(
		SourceTab->rect().center());
	sendMouseEvent(SourceTab, QEvent::MouseButtonPress, PressPos,
		Qt::LeftButton, Qt::LeftButton);
	const QPoint UndockPos = PressPos
		+ QPoint(0, CDockManager::startDragDistance());
	sendMouseEvent(SourceTab, QEvent::MouseMove, UndockPos,
		Qt::NoButton, Qt::LeftButton);
	QCOMPARE(SourceTab->dragState(), DraggingFloatingWidget);

	auto Preview = Manager.findChild<CFloatingDragPreview*>();
	QVERIFY(Preview);
	QCOMPARE(Preview->size(), SourceAreaSize);

	const QPoint TargetHeaderPos = TargetArea->titleBar()->mapToGlobal(
		TargetArea->titleBar()->rect().center());
	sendMouseEvent(SourceTab, QEvent::MouseMove, TargetHeaderPos,
		Qt::NoButton, Qt::LeftButton);
	sendMouseEvent(SourceTab, QEvent::MouseButtonRelease, TargetHeaderPos,
		Qt::LeftButton, Qt::NoButton);
	QCOMPARE(SourceTab->dragState(), DraggingInactive);
	QCOMPARE(Source->dockAreaWidget(), TargetArea);
	QCOMPARE(TargetArea->currentDockWidget(), Source);
	QCOMPARE(TargetArea->dockWidgetsCount(), 2);
	QCOMPARE(TargetArea->dockWidget(0), Target);
	QCOMPARE(TargetArea->dockWidget(1), Source);
	QCOMPARE(TargetArea->titleBar()->tabBar()->externalTabDragPreviewWidth(), 0);
	QVERIFY(tabSlidesSettled(TargetArea->titleBar()->tabBar()));
}

QTEST_MAIN(TabDragTest)
#include "TabDragTest.moc"
