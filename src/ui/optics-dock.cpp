/*
 * RabbitFX v4 - 直播桥风自适应全中文 Qt6 动画摄影工作台 + 画面实时吸色
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "optics-dock.hpp"

#include "../preset/preset-manager.hpp"
#include "../preset/scene-asset-loader.hpp"
#include "i18n.hpp"
#include "preset-studio-dialog.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QMetaObject>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShortcut>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <set>

namespace ovfx {

namespace {

constexpr const char *kDockId = "rabbitfx_workbench_dock";
OpticsDock *g_dock_instance = nullptr;

// 7 global OBS Frontend Hotkeys (Wide Reset + Camera Shots #1..#6), persisted with Scene Collections
constexpr int kCamHotkeyCount = 7;
obs_hotkey_id g_cam_hotkeys[kCamHotkeyCount] = {
	OBS_INVALID_HOTKEY_ID, OBS_INVALID_HOTKEY_ID, OBS_INVALID_HOTKEY_ID, OBS_INVALID_HOTKEY_ID,
	OBS_INVALID_HOTKEY_ID, OBS_INVALID_HOTKEY_ID, OBS_INVALID_HOTKEY_ID,
};
constexpr const char *kCamHotkeyKeys[kCamHotkeyCount] = {
	"rabbitfx.cam.wide",  "rabbitfx.cam.shot1", "rabbitfx.cam.shot2", "rabbitfx.cam.shot3",
	"rabbitfx.cam.shot4", "rabbitfx.cam.shot5", "rabbitfx.cam.shot6",
};

void on_cam_hotkey_triggered(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed || !g_dock_instance)
		return;
	const int slot = static_cast<int>(reinterpret_cast<intptr_t>(data));
	QMetaObject::invokeMethod(g_dock_instance, "triggerCameraShotHotkey", Qt::QueuedConnection, Q_ARG(int, slot));
}

void on_obs_frontend_save_hotkeys(obs_data_t *save_data, bool saving, void *)
{
	if (!save_data)
		return;
	for (int i = 0; i < kCamHotkeyCount; ++i) {
		if (g_cam_hotkeys[i] == OBS_INVALID_HOTKEY_ID)
			continue;
		if (saving) {
			obs_data_array_t *arr = obs_hotkey_save(g_cam_hotkeys[i]);
			obs_data_set_array(save_data, kCamHotkeyKeys[i], arr);
			obs_data_array_release(arr);
		} else {
			obs_data_array_t *arr = obs_data_get_array(save_data, kCamHotkeyKeys[i]);
			obs_hotkey_load(g_cam_hotkeys[i], arr);
			obs_data_array_release(arr);
		}
	}
}

void register_camera_hotkeys()
{
	for (int i = 0; i < kCamHotkeyCount; ++i) {
		if (g_cam_hotkeys[i] != OBS_INVALID_HOTKEY_ID)
			continue;
		std::string desc = (i == 0) ? LS("RabbitFX: 运镜重置（全景）", "RabbitFX: Camera Reset (Wide)")
					    : (LS("RabbitFX: 运镜机位 #", "RabbitFX: Camera Shot #") + std::to_string(i));
		g_cam_hotkeys[i] = obs_hotkey_register_frontend(
			kCamHotkeyKeys[i], desc.c_str(), on_cam_hotkey_triggered,
			reinterpret_cast<void *>(static_cast<intptr_t>(i)));
	}
	obs_frontend_add_save_callback(on_obs_frontend_save_hotkeys, nullptr);
}

void unregister_camera_hotkeys()
{
	obs_frontend_remove_save_callback(on_obs_frontend_save_hotkeys, nullptr);
	for (int i = 0; i < kCamHotkeyCount; ++i) {
		if (g_cam_hotkeys[i] != OBS_INVALID_HOTKEY_ID) {
			obs_hotkey_unregister(g_cam_hotkeys[i]);
			g_cam_hotkeys[i] = OBS_INVALID_HOTKEY_ID;
		}
	}
}

// Prevent mouse wheel from accidentally nudging sliders/combos while scrolling the dock;
// ignoring the wheel event lets the parent QScrollArea scroll smoothly instead.
// Supports left double-click anywhere on the track or handle to reset to default cleanly.
class NoWheelSlider : public QSlider {
public:
	explicit NoWheelSlider(Qt::Orientation orientation, QWidget *parent = nullptr) : QSlider(orientation, parent)
	{
		setFocusPolicy(Qt::ClickFocus);
	}

	void setResetCallback(std::function<void()> cb) { reset_cb_ = std::move(cb); }

protected:
	void wheelEvent(QWheelEvent *event) override { event->ignore(); }

	void mouseDoubleClickEvent(QMouseEvent *event) override
	{
		if (event->button() == Qt::LeftButton && reset_cb_) {
			ignore_until_release_ = true;
			setSliderDown(false);
			reset_cb_();
			event->accept();
			return;
		}
		QSlider::mouseDoubleClickEvent(event);
	}

	void mouseMoveEvent(QMouseEvent *event) override
	{
		if (ignore_until_release_) {
			event->accept();
			return;
		}
		QSlider::mouseMoveEvent(event);
	}

	void mouseReleaseEvent(QMouseEvent *event) override
	{
		if (ignore_until_release_) {
			ignore_until_release_ = false;
			event->accept();
			return;
		}
		QSlider::mouseReleaseEvent(event);
	}

private:
	std::function<void()> reset_cb_;
	bool ignore_until_release_ = false;
};

class NoWheelComboBox : public QComboBox {
public:
	explicit NoWheelComboBox(QWidget *parent = nullptr) : QComboBox(parent) { setFocusPolicy(Qt::ClickFocus); }

protected:
	void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

class NoWheelDoubleSpinBox : public QDoubleSpinBox {
public:
	explicit NoWheelDoubleSpinBox(QWidget *parent = nullptr) : QDoubleSpinBox(parent)
	{
		setFocusPolicy(Qt::ClickFocus);
		setButtonSymbols(QAbstractSpinBox::NoButtons);
		setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		setKeyboardTracking(false);
		setFixedHeight(22);
		setToolTip(LQ("点击可直接输入精确数值并按回车生效", "Click to type an exact value and press Enter"));
	}

protected:
	void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

void configure_responsive_combo(QComboBox *cb)
{
	cb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	cb->setMinimumContentsLength(5);
	cb->setMinimumWidth(0);
	cb->setFixedHeight(28);
}

QScrollArea *make_responsive_scroll(QWidget *page)
{
	auto *scroll = new QScrollArea();
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }"
			      "QScrollArea > QWidget > QWidget { background: transparent; }");
	scroll->setWidget(page);
	return scroll;
}

bool is_managed_source_name(const std::string &name)
{
	const std::string prefix(SceneAssetLoader::kNamePrefix);
	return name.rfind(prefix, 0) == 0;
}

std::vector<std::string> strip_managed_names(const std::vector<std::string> &names)
{
	std::vector<std::string> out;
	out.reserve(names.size());
	for (const auto &n : names) {
		if (!is_managed_source_name(n))
			out.push_back(n);
	}
	return out;
}

std::unordered_map<std::string, float> strip_managed_blurs(const std::unordered_map<std::string, float> &bmap)
{
	std::unordered_map<std::string, float> out;
	for (const auto &kv : bmap) {
		if (!is_managed_source_name(kv.first))
			out.emplace(kv.first, kv.second);
	}
	return out;
}

std::string get_current_obs_collection_name()
{
	char *raw = obs_frontend_get_current_scene_collection();
	if (!raw)
		return "default";
	std::string res(raw);
	bfree(raw);
	return res.empty() ? "default" : res;
}

std::string get_current_obs_scene_name()
{
	obs_source_t *sc = obs_frontend_get_current_scene();
	if (!sc)
		return "";
	const char *nm = obs_source_get_name(sc);
	std::string res(nm ? nm : "");
	obs_source_release(sc);
	return res;
}

void on_obs_frontend_event(enum obs_frontend_event event, void *private_data)
{
	auto *dock = static_cast<OpticsDock *>(private_data);
	if (!dock)
		return;
	switch (event) {
	case OBS_FRONTEND_EVENT_SCENE_CHANGED:
		QMetaObject::invokeMethod(dock, "onObsSceneChanged", Qt::QueuedConnection);
		break;
	case OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_RENAMED:
		QMetaObject::invokeMethod(dock, "onObsSceneListChanged", Qt::QueuedConnection);
		break;
	default:
		break;
	}
}

} // namespace

// =============================================================================
// OpticsDock
// =============================================================================

OpticsDock::OpticsDock(QWidget *parent) : QWidget(parent)
{
	setObjectName("ovfxDockRoot");
	setMinimumWidth(220);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

	QFont base_font("MiSans");
	base_font.setStyleHint(QFont::SansSerif);
	setFont(base_font);

	setStyleSheet(
		"QWidget#ovfxDockRoot { background: #101218; color: #E2E8F0; "
		"font-family: 'MiSans', 'MiSans VF', 'MiSans Normal', 'Microsoft YaHei UI', 'Segoe UI Emoji', 'Segoe UI Symbol', sans-serif; }"
		"QWidget#ovfxDockRoot * { font-family: 'MiSans', 'MiSans VF', 'MiSans Normal', 'Microsoft YaHei UI', 'Segoe UI Emoji', 'Segoe UI Symbol', sans-serif; }"
		"QLabel { color: #CBD5E1; background: transparent; }"
		"QLabel#ovfxItemHint { color: #94A3B8; font-size: 10.5px; background: rgba(56, 189, 248, 0.07); "
		"border-left: 2px solid #38BDF8; border-radius: 3px; padding: 3px 6px; }"
		"QComboBox { background: #141822; color: #F1F5F9; border: 1px solid #283044; border-radius: 6px; "
		"padding: 2px 8px; font-size: 12px; }"
		"QComboBox:hover { border-color: #4F6AF5; }"
		"QComboBox::drop-down { border: none; width: 18px; }"
		"QComboBox QAbstractItemView { background: #171B24; color: #F1F5F9; border: 1px solid #334155; "
		"selection-background-color: #3B5BDB; selection-color: #FFFFFF; outline: none; }"
		"QLineEdit { background: #141822; color: #E2E8F0; border: 1px solid #283044; border-radius: 6px; "
		"padding: 3px 8px; font-size: 11.5px; }"
		"QDoubleSpinBox { background: #11151F; color: #7DD3FC; font-size: 11px; font-weight: bold; "
		"font-family: Consolas, 'Segoe UI', monospace; padding: 1px 6px; border-radius: 5px; "
		"border: 1px solid #22293C; min-width: 58px; max-width: 82px; }"
		"QDoubleSpinBox:hover { border-color: #3B4E73; color: #BAE6FD; }"
		"QDoubleSpinBox:focus { background: #161C2B; border-color: #38BDF8; color: #FFFFFF; }"
		"QPushButton { background: #1E2433; color: #E2E8F0; border: 1px solid #2D364B; border-radius: 6px; "
		"padding: 4px 8px; font-size: 11.5px; }"
		"QPushButton:hover { background: #262E42; border-color: #4F6AF5; color: #FFFFFF; }"
		"QPushButton:pressed { background: #191E2B; }"
		"QPushButton#ovfxPrimaryBtn { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #5B7CFA, stop:1 #38BDF8); "
		"color: #FFFFFF; border: none; font-weight: bold; }"
		"QPushButton#ovfxPrimaryBtn:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #6C8BFF, stop:1 #56CCF2); }"
		"QPushButton#ovfxStudioBtn { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7C3AED, stop:1 #38BDF8); "
		"color: #FFFFFF; border: none; font-weight: bold; }"
		"QPushButton#ovfxStudioBtn:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8B5CF6, stop:1 #56CCF2); }"
		"QProgressBar#ovfxDlBar { background: #1D2435; border: none; border-radius: 3px; height: 6px; }"
		"QProgressBar#ovfxDlBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #5B7CFA, stop:1 #38BDF8); border-radius: 3px; }"
		"QPushButton#ovfxAbBtn { background: #1B2130; color: #94A3B8; border: 1px solid #2D364B; border-radius: 6px; "
		"font-size: 11.5px; font-weight: bold; padding: 0 8px; }"
		"QPushButton#ovfxAbBtn:hover { border-color: #38BDF8; color: #E2E8F0; }"
		"QPushButton#ovfxAbBtn:checked { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #0284C7, stop:1 #38BDF8); "
		"color: #FFFFFF; border-color: #7DD3FC; }"
		"QPushButton#ovfxResetBtn { background: #261B24; color: #FDA4AF; border: 1px solid #4C2836; border-radius: 6px; "
		"font-size: 11.5px; font-weight: bold; padding: 0 7px; }"
		"QPushButton#ovfxResetBtn:hover { background: #3B202E; border-color: #FB7185; color: #FFFFFF; }"
		"QPushButton#ovfxUndoBtn { background: #1B2130; color: #CBD5E1; border: 1px solid #2D364B; border-radius: 6px; "
		"font-size: 11.5px; font-weight: bold; padding: 0 7px; }"
		"QPushButton#ovfxUndoBtn:hover:enabled { background: #242E44; border-color: #38BDF8; color: #FFFFFF; }"
		"QPushButton#ovfxUndoBtn:disabled { background: #141822; color: #475569; border-color: #1E2433; }"
		"QPushButton#ovfxLangBtn { background: #1B2233; color: #7DD3FC; border: 1px solid #2F3C59; border-radius: 9px; "
		"font-size: 10px; font-weight: bold; padding: 0 7px; }"
		"QPushButton#ovfxLangBtn:hover { background: rgba(56, 189, 248, 0.22); border-color: #38BDF8; color: #FFFFFF; }"
		"QPushButton#ovfxFollowBtn { background: #1B2130; color: #94A3B8; border: 1px solid #2D364B; border-radius: 6px; "
		"font-size: 11px; padding: 0 7px; }"
		"QPushButton#ovfxFollowBtn:hover { border-color: #38BDF8; color: #E2E8F0; }"
		"QPushButton#ovfxFollowBtn:checked { background: rgba(16, 185, 129, 0.20); color: #6EE7B7; border-color: #10B981; font-weight: bold; }"
		"QPushButton#ovfxQuickAttachBtn { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #0EA5E9, stop:1 #6366F1); "
		"color: #FFFFFF; border: 1px solid rgba(125, 211, 252, 0.45); border-radius: 7px; font-size: 11.5px; font-weight: bold; padding: 0 10px; }"
		"QPushButton#ovfxQuickAttachBtn:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #38BDF8, stop:1 #818CF8); }"
		"QPushButton#ovfxBindBtn { background: #1B2130; color: #94A3B8; border: 1px solid #2A3347; border-radius: 5px; "
		"font-size: 10.5px; padding: 0 7px; }"
		"QPushButton#ovfxBindBtn:hover { border-color: #5B7CFA; color: #E2E8F0; }"
		"QPushButton#ovfxBindBtn:checked { background: rgba(91, 124, 250, 0.24); color: #C7D2FE; border-color: #5B7CFA; font-weight: bold; }"
		"QPushButton#ovfxMagicBtn { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #6366F1, stop:0.5 #3B82F6, stop:1 #06B6D4); "
		"color: #FFFFFF; border: 1px solid rgba(125, 211, 252, 0.45); border-radius: 7px; "
		"font-size: 12px; font-weight: bold; padding: 0 10px; }"
		"QPushButton#ovfxMagicBtn:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7477FF, stop:0.5 #5294FF, stop:1 #22D3EE); }"
		"QPushButton#ovfxMagicBtn:pressed { background: #4F46E5; }"
		"QPushButton#ovfxTagChar { background: #1B2130; color: #94A3B8; border: 1px solid #2A3347; border-radius: 5px; "
		"font-size: 10.5px; padding: 1px 6px; }"
		"QPushButton#ovfxTagChar:hover { border-color: #5B7CFA; color: #E2E8F0; }"
		"QPushButton#ovfxTagChar:checked { background: rgba(91, 124, 250, 0.28); color: #C7D2FE; border-color: #5B7CFA; font-weight: bold; }"
		"QPushButton#ovfxTagUi { background: #1B2130; color: #94A3B8; border: 1px solid #2A3347; border-radius: 5px; "
		"font-size: 10.5px; padding: 1px 6px; }"
		"QPushButton#ovfxTagUi:hover { border-color: #38BDF8; color: #E2E8F0; }"
		"QPushButton#ovfxTagUi:checked { background: rgba(56, 189, 248, 0.24); color: #BAE6FD; border-color: #38BDF8; font-weight: bold; }"
		"QPushButton#ovfxTagBlur { background: #1B2130; color: #94A3B8; border: 1px solid #2A3347; border-radius: 5px; "
		"font-size: 10.5px; padding: 1px 6px; }"
		"QPushButton#ovfxTagBlur:hover { border-color: #F59E0B; color: #E2E8F0; }"
		"QPushButton#ovfxTagBlur:checked { background: rgba(245, 158, 11, 0.24); color: #FDE68A; border-color: #F59E0B; font-weight: bold; }"
		"QPushButton#ovfxTagMosaic { background: #1B2130; color: #94A3B8; border: 1px solid #2A3347; border-radius: 5px; "
		"font-size: 10.5px; padding: 1px 6px; }"
		"QPushButton#ovfxTagMosaic:hover { border-color: #10B981; color: #E2E8F0; }"
		"QPushButton#ovfxTagMosaic:checked { background: rgba(16, 185, 129, 0.24); color: #A7F3D0; border-color: #10B981; font-weight: bold; }"
		"QSlider::groove:horizontal { height: 4px; background: #252C3E; border-radius: 2px; }"
		"QSlider::sub-page:horizontal { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #5B7CFA, stop:1 #38BDF8); "
		"border-radius: 2px; }"
		"QSlider::handle:horizontal { width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; "
		"background: #F8FAFC; border: 2px solid #38BDF8; }"
		"QSlider::handle:horizontal:hover { background: #FFFFFF; border-color: #7DD3FC; }"
		"QListWidget { background: #131720; color: #E2E8F0; border: 1px solid #262E42; border-radius: 7px; padding: 3px; }"
		"QListWidget::item { padding: 5px 6px; border-radius: 5px; }"
		"QListWidget::item:hover { background: #1D2434; }"
		"QListWidget::item:selected { background: rgba(91, 124, 250, 0.25); color: #FFFFFF; }"
		"QScrollBar:vertical { background: transparent; width: 6px; margin: 2px 0; }"
		"QScrollBar::handle:vertical { background: #2E374C; border-radius: 3px; min-height: 24px; }"
		"QScrollBar::handle:vertical:hover { background: #4B5B7D; }"
		"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
		"QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }");

	root_layout_ = new QVBoxLayout(this);
	root_layout_->setContentsMargins(0, 0, 0, 0);
	root_layout_->setSpacing(0);
	buildUi();

	undo_commit_timer_ = new QTimer(this);
	undo_commit_timer_->setSingleShot(true);
	undo_commit_timer_->setInterval(400);
	connect(undo_commit_timer_, &QTimer::timeout, this, &OpticsDock::flushPendingUndo);

	auto *undo_sc = new QShortcut(QKeySequence::Undo, this);
	undo_sc->setContext(Qt::WidgetWithChildrenShortcut);
	connect(undo_sc, &QShortcut::activated, this, &OpticsDock::onUndoClicked);

	auto *redo_sc = new QShortcut(QKeySequence::Redo, this);
	redo_sc->setContext(Qt::WidgetWithChildrenShortcut);
	connect(redo_sc, &QShortcut::activated, this, &OpticsDock::onRedoClicked);

	AnimeFilter::set_registry_changed_callback([]() {
		if (g_dock_instance) {
			QMetaObject::invokeMethod(g_dock_instance, "refreshInstances", Qt::QueuedConnection);
		}
	});

	persist_timer_ = new QTimer(this);
	persist_timer_->setSingleShot(true);
	persist_timer_->setInterval(250);
	connect(persist_timer_, &QTimer::timeout, this, &OpticsDock::flushPendingPersist);

	telemetry_timer_ = new QTimer(this);
	connect(telemetry_timer_, &QTimer::timeout, this, &OpticsDock::updateTelemetry);
	telemetry_timer_->start(750);

	beat_ui_timer_ = new QTimer(this);
	connect(beat_ui_timer_, &QTimer::timeout, this, &OpticsDock::updateBeatMonitor);
	beat_ui_timer_->start(60);

	obs_frontend_add_event_callback(on_obs_frontend_event, this);

	refreshPresets();
	refreshCameraShots();
	refreshAudioSources();
	refreshInstances();
	refreshSceneBindings();
	syncActiveObsScene(false);
	applyResponsiveLayout(width() > 0 ? width() : 320);
}

OpticsDock::~OpticsDock()
{
	obs_frontend_remove_event_callback(on_obs_frontend_event, this);
	flushPendingPersist();
	asset_downloader_.cancel();
	AnimeFilter::set_registry_changed_callback(nullptr);
	if (g_dock_instance == this)
		g_dock_instance = nullptr;
}

void OpticsDock::register_dock()
{
	if (g_dock_instance)
		return;
	g_dock_instance = new OpticsDock();
	if (!obs_frontend_add_dock_by_id(kDockId, obs_module_text("DockTitle"), g_dock_instance)) {
		obs_log(LOG_WARNING, "Failed to register RabbitFX dock via obs_frontend_add_dock_by_id.");
		delete g_dock_instance;
		g_dock_instance = nullptr;
		return;
	}
	register_camera_hotkeys();
}

void OpticsDock::unregister_dock()
{
	unregister_camera_hotkeys();
	if (g_dock_instance) {
		obs_frontend_remove_dock(kDockId);
		g_dock_instance = nullptr;
	}
}

void OpticsDock::show_dock()
{
	if (!g_dock_instance)
		return;
	QMetaObject::invokeMethod(
		g_dock_instance,
		[]() {
			if (!g_dock_instance)
				return;
			QWidget *top = g_dock_instance->parentWidget();
			if (top) {
				top->show();
				top->raise();
				top->activateWindow();
			} else {
				g_dock_instance->show();
			}
			g_dock_instance->refreshInstances();
		},
		Qt::QueuedConnection);
}

void show_workbench_dock()
{
	OpticsDock::show_dock();
}

void OpticsDock::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	applyResponsiveLayout(event->size().width());
}

void OpticsDock::applyResponsiveLayout(int w)
{
	const int target_cols = (w >= 420) ? 2 : 1;
	if (target_cols != current_preset_cols_) {
		current_preset_cols_ = target_cols;
		rebuildPresetCardGrid(target_cols);
	}

	const int compact_actions = (w < 310) ? 1 : 0;
	if (compact_actions != current_compact_actions_) {
		current_compact_actions_ = compact_actions;
		rebuildPresetActionBar(compact_actions == 1);
	}

	const int rig_vertical = (w < 355) ? 1 : 0;
	if (rig_layout_ && rig_vertical != current_rig_vertical_) {
		current_rig_vertical_ = rig_vertical;
		rig_layout_->setDirection(rig_vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
		if (light_dial_) {
			rig_layout_->setAlignment(light_dial_, rig_vertical ? Qt::AlignHCenter : Qt::AlignVCenter);
		}
	}
}

void OpticsDock::buildUi()
{
	ui_container_ = new QWidget(this);
	ui_container_->setStyleSheet("background: transparent;");
	root_layout_->addWidget(ui_container_);

	auto *root = new QVBoxLayout(ui_container_);
	root->setContentsMargins(8, 8, 8, 8);
	root->setSpacing(8);

	// --- 顶部控制头卡片 ---
	auto *hdr_card = new StudioCard();
	auto *hlay = hdr_card->bodyLayout();
	hlay->setContentsMargins(10, 9, 10, 9);
	hlay->setSpacing(7);

	// 第 1 行：品牌标识 + 运行状态胶囊 + 性能耗时 + 中/EN 切换
	auto *brand_row = new QHBoxLayout();
	brand_row->setSpacing(6);

	auto *brand_icon = new QLabel();
	brand_icon->setFixedSize(20, 20);
	brand_icon->setScaledContents(true);
	if (char *icon_path = obs_module_file("icon.png")) {
		QPixmap pm(QString::fromUtf8(icon_path));
		bfree(icon_path);
		if (!pm.isNull()) {
			brand_icon->setPixmap(pm.scaled(40, 40, Qt::KeepAspectRatio, Qt::SmoothTransformation));
		}
	}
	if (brand_icon->pixmap().isNull()) {
		brand_icon->setFixedSize(8, 8);
		brand_icon->setStyleSheet(
			"border-radius: 4px; background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #80DFE3, stop:1 #F16097);");
	}

	status_pill_ = new QLabel(LQ("未绑定滤镜", "No Filter"));
	status_pill_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
	status_pill_->setStyleSheet(
		"QLabel { padding: 2px 8px; border-radius: 9px; background: #232A3B; color: #CBD5E1; font-size: 11px; }");

	telemetry_label_ = new QLabel("-- ms");
	telemetry_label_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	telemetry_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	telemetry_label_->setStyleSheet(
		"QLabel { color: #7DD3FC; font-size: 10.5px; font-family: Consolas, 'Segoe UI', monospace; }");

	lang_btn_ = new QPushButton(is_en() ? QString::fromUtf8("中文") : QStringLiteral("EN"));
	lang_btn_->setObjectName("ovfxLangBtn");
	lang_btn_->setFixedHeight(20);
	lang_btn_->setCursor(Qt::PointingHandCursor);
	lang_btn_->setToolTip(LQ("Switch UI language to English", "切换界面语言为简体中文"));
	connect(lang_btn_, &QPushButton::clicked, this, &OpticsDock::onToggleLanguageClicked);

	brand_row->addWidget(brand_icon);
	brand_row->addWidget(status_pill_);
	brand_row->addWidget(telemetry_label_, 1);
	brand_row->addWidget(lang_btn_);
	hlay->addLayout(brand_row);

	// 第 2 行：目标滤镜实例选择 + 跟随场景 + 刷新
	auto *inst_row = new QHBoxLayout();
	inst_row->setSpacing(5);

	instance_combo_ = new NoWheelComboBox();
	configure_responsive_combo(instance_combo_);

	follow_scene_btn_ = new QPushButton(LQ("🔗 跟随", "🔗 Auto"));
	follow_scene_btn_->setObjectName("ovfxFollowBtn");
	follow_scene_btn_->setCheckable(true);
	follow_scene_btn_->setChecked(PresetManager::instance().auto_follow_scene());
	follow_scene_btn_->setFixedHeight(28);
	follow_scene_btn_->setCursor(Qt::PointingHandCursor);
	follow_scene_btn_->setToolTip(LQ(
		"开启后：在 OBS 中切换不同场景时，工作台自动同步到对应场景的滤镜，并自动丝滑切换到该场景绑定的预设",
		"Auto-follow active OBS scene: switches Workbench to the scene's filter and smoothly morphs to its bound preset"));

	auto *refresh_btn = new QPushButton(LQ("刷新", "Scan"));
	refresh_btn->setFixedSize(is_en() ? 46 : 42, 28);
	refresh_btn->setCursor(Qt::PointingHandCursor);
	refresh_btn->setToolTip(LQ("重新检测已添加本滤镜的 OBS 场景", "Rescan OBS scenes with RabbitFX attached"));

	inst_row->addWidget(instance_combo_, 1);
	inst_row->addWidget(follow_scene_btn_);
	inst_row->addWidget(refresh_btn);
	hlay->addLayout(inst_row);

	// 当切到尚未挂载 RabbitFX 的 OBS 场景时自动浮现的一键开启按钮
	quick_attach_btn_ = new QPushButton();
	quick_attach_btn_->setObjectName("ovfxQuickAttachBtn");
	quick_attach_btn_->setFixedHeight(28);
	quick_attach_btn_->setMinimumWidth(0);
	quick_attach_btn_->setCursor(Qt::PointingHandCursor);
	quick_attach_btn_->setVisible(false);
	hlay->addWidget(quick_attach_btn_);

	// 第 3 行：全局快捷操作条（撤销 / A/B对比 / 一键重置）
	auto *act_row = new QHBoxLayout();
	act_row->setSpacing(5);

	undo_btn_ = new QPushButton(LQ("↶ 撤销", "↶ Undo"));
	undo_btn_->setObjectName("ovfxUndoBtn");
	undo_btn_->setFixedHeight(26);
	undo_btn_->setMinimumWidth(0);
	undo_btn_->setEnabled(false);
	undo_btn_->setCursor(Qt::PointingHandCursor);
	undo_btn_->setToolTip(LQ("退回上一步操作（快捷键 Ctrl+Z）", "Undo last change (Ctrl+Z)"));

	ab_toggle_btn_ = new QPushButton(LQ("◐ 对比", "◐ A/B"));
	ab_toggle_btn_->setObjectName("ovfxAbBtn");
	ab_toggle_btn_->setCheckable(true);
	ab_toggle_btn_->setFixedHeight(26);
	ab_toggle_btn_->setMinimumWidth(0);
	ab_toggle_btn_->setCursor(Qt::PointingHandCursor);
	ab_toggle_btn_->setToolTip(LQ("左右分屏对比原画和加完滤镜后的效果", "Split-screen compare original vs graded"));

	auto *top_reset_btn = new QPushButton(LQ("↺ 重置", "↺ Reset"));
	top_reset_btn->setObjectName("ovfxResetBtn");
	top_reset_btn->setFixedHeight(26);
	top_reset_btn->setMinimumWidth(0);
	top_reset_btn->setCursor(Qt::PointingHandCursor);
	top_reset_btn->setToolTip(LQ("一键清空所有特效和模糊，立刻回到干净原画（误点可点撤销）",
				     "Clear all effects & blur back to original (undoable)"));

	act_row->addWidget(undo_btn_, 1);
	act_row->addWidget(ab_toggle_btn_, 1);
	act_row->addWidget(top_reset_btn, 1);
	hlay->addLayout(act_row);

	connect(refresh_btn, &QPushButton::clicked, this, [this]() {
		refreshInstances();
		refreshSceneBindings();
		syncActiveObsScene(false);
	});
	connect(follow_scene_btn_, &QPushButton::toggled, this, [this](bool checked) {
		PresetManager::instance().set_auto_follow_scene(checked);
		if (checked)
			syncActiveObsScene(true);
	});
	connect(quick_attach_btn_, &QPushButton::clicked, this, &OpticsDock::onAttachToCurrentSceneClicked);
	connect(undo_btn_, &QPushButton::clicked, this, &OpticsDock::onUndoClicked);
	connect(top_reset_btn, &QPushButton::clicked, this, &OpticsDock::onResetAllToClean);
	connect(instance_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_)
			return;
		active_handle_ = idx >= 0 ? reinterpret_cast<void *>(instance_combo_->itemData(idx).value<quintptr>())
					  : nullptr;
		clearUndoHistory();
		loadSelectedInstanceToUi();
	});
	connect(ab_toggle_btn_, &QPushButton::toggled, this, [this](bool checked) {
		ab_slider_bar_->setVisible(checked);
		if (syncing_ui_)
			return;
		working_params_.ab_compare_enabled = checked;
		pushUiParamsToFilter(false, true);
	});

	// 折叠式 A/B 分割线微调条
	ab_slider_bar_ = new QWidget();
	ab_slider_bar_->setStyleSheet("background: transparent;");
	auto *ab_lay = new QVBoxLayout(ab_slider_bar_);
	ab_lay->setContentsMargins(0, 2, 0, 0);
	ab_lay->setSpacing(2);
	addFloatSlider(
		ab_lay, LQ("◐ 对比分割线", "◐ Split Line"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.ab_split_pos; },
		[](FxParams &p, float v) { p.ab_split_pos = v; },
		LQ("左右拖动这条线，一边看原图，一边看成片", "Drag left/right to compare original vs graded"));
	ab_slider_bar_->setVisible(false);
	hlay->addWidget(ab_slider_bar_);

	root->addWidget(hdr_card);

	// --- 分段胶囊导航栏 ---
	nav_bar_ = new SegmentedNavBar({LQ("⚡ 出片", "⚡ Quick"), LQ("🎥 运镜", "🎥 Cam"), LQ("🎛️ 调光", "🎛️ Grade"),
					LQ("📑 图层", "📑 Layer")});
	root->addWidget(nav_bar_);

	pages_stack_ = new QStackedWidget();
	pages_stack_->setStyleSheet("background: transparent;");
	pages_stack_->addWidget(buildQuickTab());
	pages_stack_->addWidget(buildCameraTab());
	pages_stack_->addWidget(buildFineTuneTab());
	pages_stack_->addWidget(buildLayersAndSettingsTab());
	root->addWidget(pages_stack_, 1);

	connect(nav_bar_, &SegmentedNavBar::currentChanged, pages_stack_, &QStackedWidget::setCurrentIndex);
}

void OpticsDock::onToggleLanguageClicked()
{
	const int saved_tab = nav_bar_ ? nav_bar_->currentIndex() : 0;
	void *saved_handle = active_handle_;
	FxParams saved_params = working_params_;

	set_ui_lang(is_en() ? UiLang::ZhCN : UiLang::EnUS, true);

	float_rows_.clear();
	bool_rows_.clear();
	color_rows_.clear();
	layer_rows_.clear();
	preset_cards_.clear();
	camera_shot_cards_.clear();
	camera_shot_grid_ = nullptr;
	cam_beat_audio_combo_ = nullptr;
	cam_beat_group_combo_ = nullptr;
	cam_beat_switch_combo_ = nullptr;
	cam_beat_order_combo_ = nullptr;
	cam_beat_rule_hint_ = nullptr;
	cam_beat_monitor_ = nullptr;
	cam_transition_combo_ = nullptr;
	cam_motion_combo_ = nullptr;
	cam_framing_widget_ = nullptr;
	rig_layout_ = nullptr;
	light_dial_ = nullptr;
	lut_path_edit_ = nullptr;
	quick_mosaic_target_combo_ = nullptr;
	mosaic_target_combo_ = nullptr;
	quality_combo_ = nullptr;
	preset_grid_ = nullptr;
	preset_actions_grid_ = nullptr;
	scene_bindings_layout_ = nullptr;
	scene_bindings_host_ = nullptr;
	layer_cards_layout_ = nullptr;
	follow_scene_btn_ = nullptr;
	quick_attach_btn_ = nullptr;
	scene_context_label_ = nullptr;
	bind_scene_btn_ = nullptr;
	current_preset_cols_ = -1;
	current_compact_actions_ = -1;
	current_rig_vertical_ = -1;
	last_status_mode_ = -1;
	last_telemetry_text_.clear();

	if (ui_container_) {
		root_layout_->removeWidget(ui_container_);
		delete ui_container_;
		ui_container_ = nullptr;
	}

	buildUi();
	if (auto *top = parentWidget()) {
		top->setWindowTitle(LQ("RabbitFX 摄影工作台", "RabbitFX Workbench"));
	}
	if (nav_bar_) {
		nav_bar_->setCurrentIndex(saved_tab);
		pages_stack_->setCurrentIndex(saved_tab);
	}

	active_handle_ = saved_handle;
	working_params_ = saved_params;
	PresetManager::instance().reload();
	refreshPresets();
	refreshCameraShots();
	refreshAudioSources();
	refreshInstances();
	refreshSceneBindings();
	syncActiveObsScene(false);
	updateUndoButtonState();
	applyResponsiveLayout(width());
}

// =============================================================================
// Tab 1: 一键出片（选角色 -> 选预设卡片 -> 画面吸色 + 6 大滑杆）
// =============================================================================
QWidget *OpticsDock::buildQuickTab()
{
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(0, 2, 2, 10);
	lay->setSpacing(8);

	// --- 卡片 1：快速绑定角色皮套源 ---
	auto *card1 = new StudioCard(
		LQ("👤 绑定角色", "👤 Character"),
		LQ("先选你的皮套或摄像头源，它下面的图层自动算背景、上面的自动算前景，光影和虚化互不打架。",
		   "Pick your VTuber avatar or camera source. Layers below become BG, layers above become FG automatically."));
	auto *c1 = card1->bodyLayout();

	auto *s1_row = new QHBoxLayout();
	s1_row->setSpacing(5);
	quick_char_combo_ = new NoWheelComboBox();
	configure_responsive_combo(quick_char_combo_);
	quick_char_combo_->setToolTip(LQ("选中你的皮套源；有多个角色或要豁免弹幕请切到「图层设置」",
					 "Select your avatar source; use the Layers tab for multi-character or chat bypass"));

	auto *rescan_btn = new QPushButton(LQ("重扫", "Scan"));
	rescan_btn->setFixedSize(is_en() ? 50 : 44, 28);
	rescan_btn->setCursor(Qt::PointingHandCursor);
	s1_row->addWidget(quick_char_combo_, 1);
	s1_row->addWidget(rescan_btn);
	c1->addLayout(s1_row);

	auto_adapt_btn_ = new QPushButton(LQ("✨ 智能一键打光", "✨ Smart Auto-Match"));
	auto_adapt_btn_->setObjectName("ovfxMagicBtn");
	auto_adapt_btn_->setFixedHeight(32);
	auto_adapt_btn_->setMinimumWidth(0);
	auto_adapt_btn_->setCursor(Qt::PointingHandCursor);
	auto_adapt_btn_->setToolTip(LQ("自动看懂当前背景颜色和人物明暗，一键调出通透融图、不发灰的电影打光（支持撤销）",
				       "Analyzes live BG light & avatar exposure to auto-tune crisp anime integration (undoable)"));
	c1->addWidget(auto_adapt_btn_);

	auto_adapt_hint_ = new QLabel();
	auto_adapt_hint_->setWordWrap(true);
	auto_adapt_hint_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	auto_adapt_hint_->setStyleSheet("color: #7DD3FC; font-size: 11px; background: transparent;");
	auto_adapt_hint_->setVisible(false);
	c1->addWidget(auto_adapt_hint_);

	lay->addWidget(card1);

	connect(rescan_btn, &QPushButton::clicked, this, &OpticsDock::refreshSceneItems);
	connect(auto_adapt_btn_, &QPushButton::clicked, this, &OpticsDock::onAutoAdaptClicked);
	connect(quick_char_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&OpticsDock::onQuickCharComboChanged);

	// --- 卡片 2：影调与多图层场景预设画廊 ---
	auto *card2 = new StudioCard(
		LQ("🎬 场景预设", "🎬 Presets"),
		LQ("点一下卡片丝滑切换氛围与背景/前景；每个 OBS 场景都能独立设置不同预设（可点「绑到此场景」或在「图层设置 → 多场景预设」里统一配置）。",
		   "Click a card to smoothly dissolve into a new look & BG/FG layers. Each OBS scene can use its own preset (click 'Bind Scene' or configure all scenes under Layers → Per-Scene Presets)."));
	auto *c2 = card2->bodyLayout();

	// 当前 OBS 场景联动状态条 + 一键绑定到当前场景
	auto *sc_row = new QHBoxLayout();
	sc_row->setContentsMargins(0, 0, 0, 1);
	sc_row->setSpacing(5);
	scene_context_label_ = new QLabel(LQ("🎬 当前场景：--", "🎬 Active Scene: --"));
	scene_context_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	scene_context_label_->setStyleSheet("color: #7DD3FC; font-size: 11px; font-weight: 600; background: transparent;");

	bind_scene_btn_ = new QPushButton(LQ("📌 绑到此场景", "📌 Bind Scene"));
	bind_scene_btn_->setObjectName("ovfxBindBtn");
	bind_scene_btn_->setCheckable(true);
	bind_scene_btn_->setFixedHeight(22);
	bind_scene_btn_->setCursor(Qt::PointingHandCursor);
	bind_scene_btn_->setToolTip(LQ(
		"把当前选中的预设绑定到当前 OBS 场景：以后每次在 OBS 切回这个场景时，都会自动丝滑过渡到这个预设",
		"Bind the current preset to the active OBS scene so switching to this scene always smoothly morphs to it"));

	sc_row->addWidget(scene_context_label_, 1);
	sc_row->addWidget(bind_scene_btn_);
	c2->addLayout(sc_row);
	connect(bind_scene_btn_, &QPushButton::clicked, this, &OpticsDock::onBindCurrentPresetToSceneClicked);

	auto *pack_row = new QHBoxLayout();
	pack_row->setSpacing(5);
	pack_filter_combo_ = new NoWheelComboBox();
	configure_responsive_combo(pack_filter_combo_);
	auto *reload_btn = new QPushButton(LQ("重载", "Reload"));
	reload_btn->setFixedSize(is_en() ? 54 : 44, 28);
	reload_btn->setCursor(Qt::PointingHandCursor);
	pack_row->addWidget(pack_filter_combo_, 1);
	pack_row->addWidget(reload_btn);
	c2->addLayout(pack_row);

	// 云端多图层自动载入开关 + 一键清理预设插入图层
	auto *asset_opt_row = new QHBoxLayout();
	asset_opt_row->setContentsMargins(0, 1, 0, 1);
	asset_opt_row->setSpacing(6);
	auto *asset_opt_lbl = new QLabel(LQ("☁ 自动拉取背景/前景", "☁ Auto-Load BG/FG"));
	asset_opt_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	asset_opt_lbl->setStyleSheet("color: #94A3B8; font-size: 11px; background: transparent;");
	asset_opt_lbl->setToolTip(LQ("打开后，点带 ☁ 的预设会自动从云端下载背景/前景并按顺序放进 OBS",
				     "When enabled, ☁ presets auto-download & place BG/FG layers in OBS"));

	auto_load_assets_toggle_ = new PillToggleSwitch();
	auto_load_assets_toggle_->setChecked(true);
	auto_load_assets_toggle_->setToolTip(asset_opt_lbl->toolTip());

	clear_layers_btn_ = new QPushButton(LQ("清图层", "Clear"));
	clear_layers_btn_->setFixedHeight(22);
	clear_layers_btn_->setCursor(Qt::PointingHandCursor);
	clear_layers_btn_->setStyleSheet(
		"QPushButton { background: #1B2130; color: #94A3B8; border: 1px solid #2A3347; border-radius: 5px; "
		"font-size: 10.5px; padding: 0 7px; }"
		"QPushButton:hover { border-color: #FB7185; color: #FDA4AF; }");
	clear_layers_btn_->setToolTip(LQ("一键移除由场景预设自动创建的 [OVFX] 图层，绝不改动你自己的皮套与源",
					 "Remove auto-created [OVFX] preset layers without touching your own sources"));

	asset_opt_row->addWidget(asset_opt_lbl, 1);
	asset_opt_row->addWidget(auto_load_assets_toggle_);
	asset_opt_row->addWidget(clear_layers_btn_);
	c2->addLayout(asset_opt_row);

	connect(clear_layers_btn_, &QPushButton::clicked, this, &OpticsDock::onClearManagedLayersClicked);
	connect(reload_btn, &QPushButton::clicked, this, [this]() {
		PresetManager::instance().reload();
		refreshPresets();
	});
	connect(pack_filter_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		[this](int) { refreshPresets(); });

	preset_grid_host_ = new QWidget();
	preset_grid_host_->setStyleSheet("background: transparent;");
	preset_grid_ = new QGridLayout(preset_grid_host_);
	preset_grid_->setContentsMargins(0, 2, 0, 2);
	preset_grid_->setSpacing(6);
	c2->addWidget(preset_grid_host_);

	addFloatSlider(
		c2, LQ("⏱️ 切换平滑时长", "⏱️ Transition Duration"), 0.0f, 3.5f, 2,
		[](const FxParams &p) { return p.morph_duration; },
		[](FxParams &p, float v) { p.morph_duration = v; },
		LQ("切换预设或切场景时，光影、色彩和背景/前景线性溶解过渡的秒数（推荐 0.70~1.30 秒；拉到 0 瞬切）",
		   "Velvety linear-light morph & BG/FG dissolve duration when switching presets or scenes (0 = instant)"),
		LQ(" 秒", " s"));

	// S3 云端素材拉取进度条（空闲时隐藏）
	auto *dl_frame = new QFrame();
	dl_frame->setObjectName("ovfxDlBox");
	dl_frame->setStyleSheet(
		"QFrame#ovfxDlBox { background: #131A29; border: 1px solid #2A3B5C; border-radius: 7px; }");
	auto *dl_lay = new QVBoxLayout(dl_frame);
	dl_lay->setContentsMargins(8, 6, 8, 6);
	dl_lay->setSpacing(4);
	auto *dl_top = new QHBoxLayout();
	dl_top->setSpacing(6);
	dl_status_label_ = new QLabel(LQ("正在连接 S3 云端素材...", "Connecting to cloud assets..."));
	dl_status_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	dl_status_label_->setStyleSheet("color: #7DD3FC; font-size: 11px; background: transparent;");
	auto *dl_cancel_btn = new QPushButton(LQ("取消", "Stop"));
	dl_cancel_btn->setFixedSize(40, 20);
	dl_cancel_btn->setCursor(Qt::PointingHandCursor);
	dl_cancel_btn->setStyleSheet(
		"QPushButton { background: #261B24; color: #FDA4AF; border: 1px solid #4C2836; border-radius: 4px; "
		"font-size: 10px; padding: 0; }"
		"QPushButton:hover { background: #3B202E; color: #FFFFFF; }");
	dl_top->addWidget(dl_status_label_, 1);
	dl_top->addWidget(dl_cancel_btn);
	dl_progress_bar_ = new QProgressBar();
	dl_progress_bar_->setObjectName("ovfxDlBar");
	dl_progress_bar_->setRange(0, 100);
	dl_progress_bar_->setValue(0);
	dl_progress_bar_->setTextVisible(false);
	dl_progress_bar_->setFixedHeight(6);
	dl_lay->addLayout(dl_top);
	dl_lay->addWidget(dl_progress_bar_);
	dl_frame->setVisible(false);
	dl_progress_box_ = dl_frame;
	c2->addWidget(dl_progress_box_);

	connect(dl_cancel_btn, &QPushButton::clicked, this, [this]() {
		++asset_req_gen_;
		asset_downloader_.cancel();
		if (dl_progress_box_)
			dl_progress_box_->setVisible(false);
		if (preset_desc_label_) {
			preset_desc_label_->setText(LQ("已取消云端素材下载（当前光影参数已生效）。",
						       "Cloud download cancelled (lighting parameters remain active)."));
			preset_desc_label_->setVisible(true);
		}
	});

	preset_desc_label_ = new QLabel();
	preset_desc_label_->setWordWrap(true);
	preset_desc_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	preset_desc_label_->setStyleSheet("color: #8B95AB; font-size: 11px;");
	preset_desc_label_->setVisible(false);
	c2->addWidget(preset_desc_label_);

	// 响应式按钮区
	auto *act_host = new QWidget();
	act_host->setStyleSheet("background: transparent;");
	preset_actions_grid_ = new QGridLayout(act_host);
	preset_actions_grid_->setContentsMargins(0, 2, 0, 0);
	preset_actions_grid_->setSpacing(5);

	import_btn_ = new QPushButton(LQ("导入预设包", "Import Pack"));
	import_btn_->setObjectName("ovfxPrimaryBtn");
	import_btn_->setFixedHeight(28);
	import_btn_->setMinimumWidth(0);
	import_btn_->setCursor(Qt::PointingHandCursor);

	studio_btn_ = new QPushButton(LQ("制作多图层场景", "Scene Studio"));
	studio_btn_->setObjectName("ovfxStudioBtn");
	studio_btn_->setFixedHeight(28);
	studio_btn_->setMinimumWidth(0);
	studio_btn_->setCursor(Qt::PointingHandCursor);
	studio_btn_->setToolTip(LQ("打开可视化多图层制作器：自由添加任意多层背景/前景 S3 链接，打包一键交付的 .ovfxpreset",
				   "Visual multi-layer creator: attach BG/FG S3/CDN links and export a 1-click .ovfxpreset"));

	save_btn_ = new QPushButton(LQ("保存", "Save"));
	save_btn_->setFixedHeight(28);
	save_btn_->setMinimumWidth(0);
	save_btn_->setCursor(Qt::PointingHandCursor);

	export_btn_ = new QPushButton(LQ("导出", "Export"));
	export_btn_->setFixedHeight(28);
	export_btn_->setMinimumWidth(0);
	export_btn_->setCursor(Qt::PointingHandCursor);

	folder_btn_ = new QPushButton(LQ("目录", "Folder"));
	folder_btn_->setFixedHeight(28);
	folder_btn_->setMinimumWidth(0);
	folder_btn_->setCursor(Qt::PointingHandCursor);

	c2->addWidget(act_host);
	lay->addWidget(card2);

	connect(import_btn_, &QPushButton::clicked, this, &OpticsDock::onImportPresetClicked);
	connect(studio_btn_, &QPushButton::clicked, this, &OpticsDock::onOpenPresetStudioClicked);
	connect(save_btn_, &QPushButton::clicked, this, &OpticsDock::onSavePresetClicked);
	connect(export_btn_, &QPushButton::clicked, this, &OpticsDock::onExportPresetClicked);
	connect(folder_btn_, &QPushButton::clicked, this, []() {
		QDesktopServices::openUrl(
			QUrl::fromLocalFile(QString::fromStdString(PresetManager::instance().user_presets_dir())));
	});

	// --- 卡片 3：画面吸色打光 + 6 大核心滑杆 ---
	auto *card3 = new StudioCard(
		LQ("🎨 快捷微调", "🎨 Quick Controls"),
		LQ("小白最常用的几个旋钮：先点「吸色」从背景取主光和暗部颜色，再调亮度和虚化就够了。",
		   "Essential controls: pick Key Light & Shadow colors from your background, then balance brightness & blur."));
	auto *c3 = card3->bodyLayout();

	addColorRow(
		c3, LQ("☀️ 主光颜色", "☀️ Key Light Color"), [](const FxParams &p) { return p.light_color; },
		[](FxParams &p, const Color3 &c) { p.light_color = c; },
		LQ("点「吸色」吸一下背景最亮的灯光或天空，人物轮廓光会马上跟着变色",
		   "Pick the brightest light or sky in your background to match rim lighting"));
	addColorRow(
		c3, LQ("🌑 暗部阴影色", "🌑 Shadow Tint"), [](const FxParams &p) { return p.shadow_color; },
		[](FxParams &p, const Color3 &c) { p.shadow_color = c; },
		LQ("点「吸色」吸一下背景最暗的地方，人物暗面就会融进背景不再像贴纸",
		   "Pick a dark area of your background so character shadows blend naturally"));

	auto *sep = new QFrame();
	sep->setFixedHeight(1);
	sep->setStyleSheet("background: #252B3B; border: none;");
	c3->addWidget(sep);

	addFloatSlider(
		c3, LQ("🎚️ 滤镜总强度", "🎚️ Master Strength"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.master_strength; },
		[](FxParams &p, float v) { p.master_strength = v; },
		LQ("嫌整体效果太重就往左拉，拉到 0 就是完全原画", "Dial down overall intensity; 0 = untouched original"));
	addFloatSlider(
		c3, LQ("👤 人物亮度", "👤 Character Exposure"), -2.0f, 1.0f, 2,
		[](const FxParams &p) { return p.char_exposure; },
		[](FxParams &p, float v) { p.char_exposure = v; },
		LQ("单独调皮套亮暗：觉得人物太亮刺眼就往左拉暗", "Adjust character brightness independently"), " EV");
	addFloatSlider(
		c3, LQ("🖼️ 背景亮度", "🖼️ Background Exposure"), -2.5f, 1.0f, 2,
		[](const FxParams &p) { return p.bg_exposure; },
		[](FxParams &p, float v) { p.bg_exposure = v; },
		LQ("单独压暗背景，让观众视线一眼聚焦到主角身上", "Dim the background to make the character pop"), " EV");
	addFloatSlider(
		c3, LQ("◎ 背景光圈模糊", "◎ BG Aperture Blur"), 0.0f, 36.0f, 1,
		[](const FxParams &p) { return p.bg_blur_radius; },
		[](FxParams &p, float v) { p.bg_blur_radius = v; },
		LQ("把背景柔和虚化成大光圈相机景深，人物保持 100% 清晰",
		   "Smooth circular iris lens blur on background while character stays razor sharp"));
	addFloatSlider(
		c3, LQ("✨ 人物融图度", "✨ Integration Mix"), 0.0f, 1.8f, 2,
		[](const FxParams &p) { return p.integration_mix; },
		[](FxParams &p, float v) { p.integration_mix = v; },
		LQ("一键增强或减弱发丝逆光、边缘包光和身后投影",
		   "Master multiplier for rim light, light wrap, and cast shadow"));
	addFloatSlider(
		c3, LQ("🌫️ 柔和氛围感", "🌫️ Atmosphere Mix"), 0.0f, 1.8f, 2,
		[](const FxParams &p) { return p.atmosphere_mix; },
		[](FxParams &p, float v) { p.atmosphere_mix = v; },
		LQ("一键增强或减弱画面柔光、发光光晕和漂浮微尘",
		   "Master multiplier for bloom, anime diffusion, rays, and dust"));
	addFloatSlider(
		c3, LQ("🔍 画面锐化", "🔍 CAS Sharpen"), 0.0f, 1.50f, 2,
		[](const FxParams &p) { return p.sharpen_strength; },
		[](FxParams &p, float v) { p.sharpen_strength = v; },
		LQ("AMD FidelityFX CAS 对比度自适应锐化：让皮套眼睛和发丝更清晰，绝不起丑陋白边（双击归零）",
		   "Contrast-Adaptive Sharpening: crisp eyes & anime lineart with zero white halos (double-click resets)"));
	addFloatSlider(
		c3, LQ("🟩 马赛克", "🟩 Mosaic"), 0.0f, 64.0f, 0,
		[](const FxParams &p) { return p.fx_mosaic; },
		[](FxParams &p, float v) { p.fx_mosaic = v; },
		LQ("正方形像素马赛克（可在下方切换全画面 / 仅角色打码 / 仅背景 / 仅指定图层，也可在「📑 图层」页单独给任意层打码）",
		   "Square pixel mosaic (choose Full Scene / Character / BG / Selected Layers below, or set per-layer mosaic in Layers tab)"),
		" px");

	auto *qmos_row = new QHBoxLayout();
	qmos_row->setContentsMargins(0, 0, 0, 2);
	qmos_row->setSpacing(5);
	quick_mosaic_target_combo_ = new NoWheelComboBox();
	configure_responsive_combo(quick_mosaic_target_combo_);
	quick_mosaic_target_combo_->setFixedHeight(25);
	quick_mosaic_target_combo_->addItem(LQ("📺 全画面像素化", "📺 Full Scene"), 0);
	quick_mosaic_target_combo_->addItem(LQ("👤 仅角色打码", "👤 Character Only"), 1);
	quick_mosaic_target_combo_->addItem(LQ("🖼 仅背景像素化", "🖼 BG Only"), 2);
	quick_mosaic_target_combo_->addItem(LQ("📑 仅指定图层", "📑 Selected Layers"), 3);

	auto *pick_mosaic_layer_btn = new QPushButton(LQ("选图层 →", "Pick Layers →"));
	pick_mosaic_layer_btn->setFixedHeight(25);
	pick_mosaic_layer_btn->setCursor(Qt::PointingHandCursor);
	pick_mosaic_layer_btn->setToolTip(
		LQ("跳转到「📑 图层」页勾选需要打码的图层，或为不同图层分别设置独立马赛克大小",
		   "Jump to Layers tab to check layers for mosaic or set independent per-layer mosaic sizes"));
	qmos_row->addWidget(quick_mosaic_target_combo_, 1);
	qmos_row->addWidget(pick_mosaic_layer_btn);
	c3->addLayout(qmos_row);

	connect(quick_mosaic_target_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.fx_mosaic_target = quick_mosaic_target_combo_->itemData(idx).toInt();
		syncWidgetsFromParams(working_params_, quick_mosaic_target_combo_);
		pushUiParamsToFilter(false, true);
	});
	connect(pick_mosaic_layer_btn, &QPushButton::clicked, this, [this]() {
		if (nav_bar_ && pages_stack_) {
			nav_bar_->setCurrentIndex(3);
			pages_stack_->setCurrentIndex(3);
		}
	});

	auto *rst_row = new QHBoxLayout();
	rst_row->setSpacing(5);
	auto *reset_preset_btn = new QPushButton(LQ("↺ 还原预设", "↺ Restore Preset"));
	reset_preset_btn->setFixedHeight(28);
	reset_preset_btn->setMinimumWidth(0);
	reset_preset_btn->setCursor(Qt::PointingHandCursor);
	auto *reset_clean_btn = new QPushButton(LQ("🧹 清零原画", "🧹 Reset Clean"));
	reset_clean_btn->setObjectName("ovfxResetBtn");
	reset_clean_btn->setFixedHeight(28);
	reset_clean_btn->setMinimumWidth(0);
	reset_clean_btn->setCursor(Qt::PointingHandCursor);
	rst_row->addWidget(reset_preset_btn, 1);
	rst_row->addWidget(reset_clean_btn, 1);
	c3->addLayout(rst_row);
	connect(reset_preset_btn, &QPushButton::clicked, this, &OpticsDock::onResetCurrentPreset);
	connect(reset_clean_btn, &QPushButton::clicked, this, &OpticsDock::onResetAllToClean);

	lay->addWidget(card3);
	lay->addStretch(1);

	return make_responsive_scroll(page);
}

// =============================================================================
// Tab 2: 🎥 电影运镜与 2.5D 视差转场（镜头机位预设 + 6 种转场风格 + 16:9 可视取景器）
// =============================================================================
QWidget *OpticsDock::buildCameraTab()
{
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(0, 2, 2, 10);
	lay->setSpacing(8);

	// --- 卡片 1：镜头机位预设 ---
	auto *shots_card = new StudioCard(
		LQ("🎥 镜头机位预设", "🎥 Camera Shots"),
		LQ("点击任意机位即可按下方转场风格丝滑 2.5D 视差运镜（背景/人物/前景层次错开移动，UI 弹幕完全静止）。支持 OBS 热键与 Stream Deck 一键切换。",
		   "Click any shot to glide with silky 2.5D parallax across BG, Character & FG while keeping UI/chat locked. Bind OBS Hotkeys / Stream Deck to cut shots live."));
	auto *sc = shots_card->bodyLayout();

	auto *grid_host = new QWidget();
	grid_host->setStyleSheet("background: transparent;");
	camera_shot_grid_ = new QGridLayout(grid_host);
	camera_shot_grid_->setContentsMargins(0, 0, 0, 0);
	camera_shot_grid_->setHorizontalSpacing(6);
	camera_shot_grid_->setVerticalSpacing(6);
	sc->addWidget(grid_host);

	auto *btn_row = new QHBoxLayout();
	btn_row->setSpacing(4);

	auto *update_shot_btn = new QPushButton(LQ("💾 更新", "💾 Update"));
	update_shot_btn->setObjectName("ovfxPrimaryBtn");
	update_shot_btn->setFixedHeight(26);
	update_shot_btn->setMinimumWidth(0);
	update_shot_btn->setCursor(Qt::PointingHandCursor);
	update_shot_btn->setToolTip(LQ("把当前画面构图与持续运镜设置保存到当前选中的机位卡片中",
				       "Save current framing & continuous motion into the currently selected shot card"));

	auto *save_shot_btn = new QPushButton(LQ("＋ 新建", "+ New"));
	save_shot_btn->setFixedHeight(26);
	save_shot_btn->setMinimumWidth(0);
	save_shot_btn->setCursor(Qt::PointingHandCursor);
	save_shot_btn->setToolTip(LQ("把当前画面构图与持续运镜另存为新机位（可选联动当前滤镜预设）",
				     "Save current framing & continuous motion as a new camera shot"));

	auto *wide_btn = new QPushButton(LQ("↺ 全景", "↺ Wide"));
	wide_btn->setFixedHeight(26);
	wide_btn->setMinimumWidth(0);
	wide_btn->setCursor(Qt::PointingHandCursor);
	wide_btn->setToolTip(LQ("丝滑运镜回到 1.00× 全景静止原画", "Smoothly glide back to static 1.00x Wide shot"));

	auto *del_btn = new QPushButton(LQ("删", "Del"));
	del_btn->setFixedHeight(26);
	del_btn->setMinimumWidth(0);
	del_btn->setCursor(Qt::PointingHandCursor);
	del_btn->setToolTip(LQ("删除当前选中的镜头机位", "Delete currently selected camera shot"));

	auto *def_btn = new QPushButton(LQ("重置", "Reset"));
	def_btn->setFixedHeight(26);
	def_btn->setMinimumWidth(0);
	def_btn->setCursor(Qt::PointingHandCursor);
	def_btn->setToolTip(LQ("恢复内置 6 个经典直播机位", "Restore 6 built-in VTuber camera shots"));

	btn_row->addWidget(update_shot_btn, 2);
	btn_row->addWidget(save_shot_btn, 2);
	btn_row->addWidget(wide_btn, 2);
	btn_row->addWidget(del_btn, 1);
	btn_row->addWidget(def_btn, 1);
	sc->addLayout(btn_row);

	auto *hk_hint = new QLabel(
		LQ("💡 OBS「设置 → 热键」搜索 RabbitFX，即可给 #1~#6 机位与回全景绑快捷键或 Stream Deck",
		   "💡 Search \"RabbitFX\" in OBS Settings → Hotkeys to bind Shots #1–#6 & Wide to keys or Stream Deck"));
	hk_hint->setWordWrap(true);
	hk_hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	hk_hint->setStyleSheet("color: #7C8AA5; font-size: 10px; background: transparent; padding-top: 2px;");
	sc->addWidget(hk_hint);

	connect(update_shot_btn, &QPushButton::clicked, this, &OpticsDock::onUpdateCameraShotClicked);
	connect(save_shot_btn, &QPushButton::clicked, this, &OpticsDock::onSaveCameraShotClicked);
	connect(wide_btn, &QPushButton::clicked, this, &OpticsDock::onResetCameraWideClicked);
	connect(del_btn, &QPushButton::clicked, this, &OpticsDock::onDeleteCameraShotClicked);
	connect(def_btn, &QPushButton::clicked, this, &OpticsDock::onResetDefaultCameraShotsClicked);
	lay->addWidget(shots_card);

	// --- 卡片 2：🎵 音频节拍自动运镜（选定音频通道 + 自动识别 BPM 节拍 + 按节拍组切镜） ---
	auto *beat_card = new StudioCard(
		LQ("🎵 音频节拍自动运镜", "🎵 Audio Beat Auto-Cam"),
		LQ("监听任意 OBS 混音轨或单独音频源（如伴奏/网易云/桌面音频），实时识别音乐节拍与 BPM，并按你设定的「节拍组」自动丝滑切换上方机位预设（关闭面板也会继续运行）。",
		   "Listen to any OBS Master Track or individual audio source (BGM/Music/Desktop), auto-detect live beats & BPM, and cut between camera shots every N beat groups."));
	auto *bc = beat_card->bodyLayout();

	addBoolToggle(
		bc, LQ("🎵 开启节拍自动切镜", "🎵 Enable Beat Auto-Cam"),
		[](const FxParams &p) { return p.cam_beat_enabled; },
		[](FxParams &p, bool v) {
			if (v)
				p.cam_enabled = true;
			p.cam_beat_enabled = v;
		},
		LQ("打开后将实时监听下方音频通道，每满指定数量的节拍组自动切到下一个镜头机位",
		   "Automatically switches camera shots on the downbeat every N detected beat groups"));

	auto *audio_row = new QHBoxLayout();
	audio_row->setSpacing(5);
	auto *audio_lbl = new QLabel(LQ("音频通道", "Channel"));
	audio_lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");
	cam_beat_audio_combo_ = new NoWheelComboBox();
	configure_responsive_combo(cam_beat_audio_combo_);
	auto *audio_scan_btn = new QPushButton(QStringLiteral("↻"));
	audio_scan_btn->setFixedSize(28, 28);
	audio_scan_btn->setCursor(Qt::PointingHandCursor);
	audio_scan_btn->setToolTip(LQ("刷新 OBS 音频源列表", "Refresh OBS audio sources"));
	audio_row->addWidget(audio_lbl);
	audio_row->addWidget(cam_beat_audio_combo_, 1);
	audio_row->addWidget(audio_scan_btn);
	bc->addLayout(audio_row);

	connect(audio_scan_btn, &QPushButton::clicked, this, &OpticsDock::refreshAudioSources);
	connect(cam_beat_audio_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.cam_beat_audio_source = cam_beat_audio_combo_->itemData(idx).toString().toStdString();
		pushUiParamsToFilter(false, true);
	});

	cam_beat_monitor_ = new BeatMonitorWidget();
	bc->addWidget(cam_beat_monitor_);

	auto *grp_row = new QHBoxLayout();
	grp_row->setSpacing(6);

	auto *gs_box = new QVBoxLayout();
	gs_box->setContentsMargins(0, 0, 0, 0);
	gs_box->setSpacing(3);
	auto *gs_lbl = new QLabel(LQ("每组拍数", "Beats / Group"));
	gs_lbl->setStyleSheet("color: #94A3B8; font-size: 10.5px; background: transparent;");
	cam_beat_group_combo_ = new NoWheelComboBox();
	configure_responsive_combo(cam_beat_group_combo_);
	cam_beat_group_combo_->setFixedHeight(26);
	cam_beat_group_combo_->addItem(LQ("1 拍 / 组", "1 Beat"), 1);
	cam_beat_group_combo_->addItem(LQ("2 拍 / 组", "2 Beats"), 2);
	cam_beat_group_combo_->addItem(LQ("3 拍 / 组 (3/4)", "3 Beats (3/4)"), 3);
	cam_beat_group_combo_->addItem(LQ("4 拍 / 组 (4/4 标准)", "4 Beats (4/4)"), 4);
	cam_beat_group_combo_->addItem(LQ("6 拍 / 组 (6/8)", "6 Beats (6/8)"), 6);
	cam_beat_group_combo_->addItem(LQ("8 拍 / 组", "8 Beats"), 8);
	cam_beat_group_combo_->addItem(LQ("16 拍 / 组", "16 Beats"), 16);
	gs_box->addWidget(gs_lbl);
	gs_box->addWidget(cam_beat_group_combo_);

	auto *sg_box = new QVBoxLayout();
	sg_box->setContentsMargins(0, 0, 0, 0);
	sg_box->setSpacing(3);
	auto *sg_lbl = new QLabel(LQ("几组切一次镜头", "Switch Every"));
	sg_lbl->setStyleSheet("color: #94A3B8; font-size: 10.5px; background: transparent;");
	cam_beat_switch_combo_ = new NoWheelComboBox();
	configure_responsive_combo(cam_beat_switch_combo_);
	cam_beat_switch_combo_->setFixedHeight(26);
	for (int g : {1, 2, 3, 4, 6, 8, 12, 16}) {
		cam_beat_switch_combo_->addItem(LQ("每 %1 个节拍组", "Every %1 Groups").arg(g), g);
	}
	sg_box->addWidget(sg_lbl);
	sg_box->addWidget(cam_beat_switch_combo_);

	grp_row->addLayout(gs_box, 1);
	grp_row->addLayout(sg_box, 1);
	bc->addLayout(grp_row);

	cam_beat_rule_hint_ = new QLabel();
	cam_beat_rule_hint_->setWordWrap(true);
	cam_beat_rule_hint_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	cam_beat_rule_hint_->setStyleSheet("color: #7DD3FC; font-size: 10.5px; background: transparent;");
	bc->addWidget(cam_beat_rule_hint_);

	connect(cam_beat_group_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.cam_beat_group_size = cam_beat_group_combo_->itemData(idx).toInt();
		updateBeatRuleHint();
		pushUiParamsToFilter(false, true);
	});
	connect(cam_beat_switch_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.cam_beat_switch_groups = cam_beat_switch_combo_->itemData(idx).toInt();
		updateBeatRuleHint();
		pushUiParamsToFilter(false, true);
	});

	auto *ord_row = new QHBoxLayout();
	ord_row->setSpacing(5);
	auto *ord_lbl = new QLabel(LQ("切镜顺序", "Order"));
	ord_lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");
	cam_beat_order_combo_ = new NoWheelComboBox();
	configure_responsive_combo(cam_beat_order_combo_);
	cam_beat_order_combo_->addItem(LQ("🔁 顺序循环", "🔁 Sequential"), 0);
	cam_beat_order_combo_->addItem(LQ("🎲 智能随机（不连重）", "🎲 Smart Shuffle"), 1);
	cam_beat_order_combo_->addItem(LQ("↔ 往返巡航", "↔ Ping-Pong"), 2);

	auto *test_cut_btn = new QPushButton(LQ("⚡ 试切", "⚡ Next"));
	test_cut_btn->setFixedHeight(28);
	test_cut_btn->setCursor(Qt::PointingHandCursor);
	test_cut_btn->setToolTip(LQ("立刻按当前切镜顺序和转场风格切到下一个机位预览效果",
				    "Immediately test-cut to the next shot using the selected cycle order & transition"));
	ord_row->addWidget(ord_lbl);
	ord_row->addWidget(cam_beat_order_combo_, 1);
	ord_row->addWidget(test_cut_btn);
	bc->addLayout(ord_row);

	connect(cam_beat_order_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.cam_beat_order = cam_beat_order_combo_->itemData(idx).toInt();
		pushUiParamsToFilter(false, true);
	});
	connect(test_cut_btn, &QPushButton::clicked, this, [this]() {
		if (!active_handle_)
			return;
		if (AnimeFilter::trigger_next_beat_shot(active_handle_)) {
			FxParams live_p{};
			if (AnimeFilter::get_instance_params(active_handle_, live_p)) {
				working_params_.cam_enabled = live_p.cam_enabled;
				working_params_.cam_pan_x = live_p.cam_pan_x;
				working_params_.cam_pan_y = live_p.cam_pan_y;
				working_params_.cam_zoom = live_p.cam_zoom;
				working_params_.cam_roll_deg = live_p.cam_roll_deg;
				working_params_.cam_parallax = live_p.cam_parallax;
				working_params_.cam_dof_rack = live_p.cam_dof_rack;
				working_params_.cam_handheld = live_p.cam_handheld;
				working_params_.cam_motion_mode = live_p.cam_motion_mode;
				working_params_.cam_motion_speed = live_p.cam_motion_speed;
				working_params_.cam_motion_amp = live_p.cam_motion_amp;
				working_params_.active_camera_shot_id = live_p.active_camera_shot_id;
				syncWidgetsFromParams(working_params_);
			}
		}
	});

	addFloatSlider(
		bc, LQ("🎚️ 节拍灵敏度", "🎚️ Beat Sensitivity"), 0.00f, 1.00f, 2,
		[](const FxParams &p) { return p.cam_beat_sensitivity; },
		[](FxParams &p, float v) { p.cam_beat_sensitivity = v; },
		LQ("往左只抓重低音强鼓点，往右连轻柔抒情歌/钢琴吉他也能敏锐踩拍（双击恢复 0.55）",
		   "Lower = strong kick drums only; Higher = picks up softer acoustic/piano beats (double-click resets to 0.55)"));

	lay->addWidget(beat_card);

	// --- 卡片 3：每机位独立持续运镜（持续移动 / 持续旋转） ---
	auto *motion_card = new StudioCard(
		LQ("🔄 机位持续运镜（移动 / 旋转）", "🔄 Per-Shot Continuous Motion"),
		LQ("为当前机位设置到达后的持续移动或旋转（自动带 2.5D 前后景视差）；调好后点上方「💾 更新」即可绑定到该机位，不同机位可各自不同！",
		   "Set continuous glide, orbit, sway, or 360° spin for this shot (with 2.5D parallax). Click \"💾 Update\" above to save it per shot!"));
	auto *mc = motion_card->bodyLayout();

	auto *m_row = new QHBoxLayout();
	m_row->setSpacing(6);
	auto *m_lbl = new QLabel(LQ("持续方式", "Motion"));
	m_lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");
	cam_motion_combo_ = new NoWheelComboBox();
	configure_responsive_combo(cam_motion_combo_);
	cam_motion_combo_->addItem(LQ("⏹ 静止（无持续运镜）", "⏹ Static (Off)"), 0);
	cam_motion_combo_->addItem(LQ("↔ 水平往返平移（2.5D 横移）", "↔ Horizontal Glide (2.5D Pan)"), 1);
	cam_motion_combo_->addItem(LQ("↕ 垂直往返升降（摇臂升降）", "↕ Vertical Crane (Tilt Glide)"), 2);
	cam_motion_combo_->addItem(LQ("🔍 呼吸推拉（缓慢缩放呼吸）", "🔍 Dolly Breathe (Slow Zoom)"), 3);
	cam_motion_combo_->addItem(LQ("🌀 环绕漂移（圆形 2.5D 轨道）", "🌀 Orbit Drift (2.5D Circular)"), 4);
	cam_motion_combo_->addItem(LQ("↻ 摇摆旋转（轻柔荷兰角摆动）", "↻ Pendulum Roll (Tilt Sway)"), 5);
	cam_motion_combo_->addItem(LQ("🔄 360° 持续旋转（匀速自转）", "🔄 Continuous 360° Spin"), 6);
	cam_motion_combo_->addItem(LQ("🎞 电影推轨（单程缓慢推进）", "🎞 Cinema Push-In (One-Way)"), 7);
	m_row->addWidget(m_lbl);
	m_row->addWidget(cam_motion_combo_, 1);
	mc->addLayout(m_row);

	connect(cam_motion_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.cam_enabled = true;
		working_params_.cam_motion_mode = cam_motion_combo_->itemData(idx).toInt();
		pushUiParamsToFilter(false, true);
	});

	addFloatSlider(
		mc, LQ("⚡ 运镜速度", "⚡ Speed"), -2.00f, 2.00f, 2,
		[](const FxParams &p) { return p.cam_motion_speed; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_motion_speed = v;
		},
		LQ("正值正向移动/顺时针旋转，负值反向移动/逆时针旋转，0 为暂停（双击恢复 0.45）",
		   "Positive = forward/clockwise, negative = reverse/counter-clockwise, 0 = paused (double-click resets to 0.45)"));

	addFloatSlider(
		mc, LQ("📐 移动/摇摆幅度", "📐 Amplitude"), 0.00f, 1.50f, 2,
		[](const FxParams &p) { return p.cam_motion_amp; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_motion_amp = v;
		},
		LQ("控制平移距离、推拉幅度或摇摆倾角范围；360° 旋转模式直接由速度控制转速（双击恢复 0.35）",
		   "Controls pan range, zoom depth, or sway angle; 360° spin uses Speed directly (double-click resets to 0.35)"));

	lay->addWidget(motion_card);

	// --- 卡片 3：电影转场与 2.5D 视差 ---
	auto *trans_card = new StudioCard(
		LQ("✨ 转场风格与 2.5D 视差", "✨ Transition & 2.5D Parallax"),
		LQ("选择切机位与切滤镜预设时的运动曲线与镜头特效；视差越大，背景/人物/前景之间的纵深立体错位感越强。",
		   "Pick the motion curve & cinema FX for shot and preset switches. Higher parallax deepens BG / Character / FG separation."));
	auto *tc = trans_card->bodyLayout();

	auto *style_row = new QHBoxLayout();
	style_row->setSpacing(6);
	auto *style_lbl = new QLabel(LQ("转场风格", "Style"));
	style_lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");
	cam_transition_combo_ = new NoWheelComboBox();
	configure_responsive_combo(cam_transition_combo_);
	cam_transition_combo_->addItem(LQ("🌊 丝滑推拉（速度模糊）", "🌊 Smooth Dolly (Velocity Blur)"), 0);
	cam_transition_combo_->addItem(LQ("⚡ 电影甩镜（高速模糊+色散）", "⚡ Whip Pan (Fast Blur + CA)"), 1);
	cam_transition_combo_->addItem(LQ("📷 失焦转场（光圈抽焦散景）", "📷 Rack Focus (Iris Defocus)"), 2);
	cam_transition_combo_->addItem(LQ("🎬 弹性推镜（动漫弹性回弹）", "🎬 Elastic Push (Spring Bounce)"), 3);
	cam_transition_combo_->addItem(LQ("✨ 眩光扫镜（暖色宽银幕闪）", "✨ Light Leak (Anamorphic Flash)"), 4);
	cam_transition_combo_->addItem(LQ("🌙 柔和暗幕（丝绒压暗过渡）", "🌙 Cinema Dip (Velvet Dark Dip)"), 5);
	style_row->addWidget(style_lbl);
	style_row->addWidget(cam_transition_combo_, 1);
	tc->addLayout(style_row);

	connect(cam_transition_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.cam_transition_style = cam_transition_combo_->itemData(idx).toInt();
		pushUiParamsToFilter(false, true);
	});

	addFloatSlider(
		tc, LQ("⏱ 转场时长", "⏱ Duration"), 0.15f, 3.50f, 2,
		[](const FxParams &p) { return p.cam_transition_dur; },
		[](FxParams &p, float v) { p.cam_transition_dur = v; },
		LQ("切机位与转场动画的耗时，建议 0.70~1.20 秒最丝滑（双击恢复 0.95s）",
		   "Camera & transition duration; 0.70–1.20s feels most silky (double-click resets to 0.95s)"),
		" s");

	addFloatSlider(
		tc, LQ("🧊 2.5D 视差深度", "🧊 2.5D Parallax"), 0.00f, 1.60f, 2,
		[](const FxParams &p) { return p.cam_parallax; },
		[](FxParams &p, float v) { p.cam_parallax = v; },
		LQ("0 = 平面缩放；0.65~1.20 = 推拉/平移时前景冲近、背景缓慢滑移的强烈 2.5D 景深立体感",
		   "0 = flat zoom; 0.65–1.20 = dramatic 2.5D separation where FG rushes past & BG glides slower"));

	addFloatSlider(
		tc, LQ("📹 手持呼吸微晃", "📹 Handheld Drift"), 0.00f, 1.00f, 2,
		[](const FxParams &p) { return p.cam_handheld; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_handheld = v;
		},
		LQ("模拟电影稳定器/手持摄像机的自然呼吸漂移，自动带动 2.5D 前后景视差",
		   "Organic cinema camera micro-drift with automatic 2.5D multi-plane parallax"));

	addBoolToggle(
		tc, LQ("切预设/场景时同步播放 2.5D 转场", "Sync 2.5D transition on preset/scene cut"),
		[](const FxParams &p) { return p.cam_sync_preset_transition; },
		[](FxParams &p, bool v) { p.cam_sync_preset_transition = v; },
		LQ("开启后，切换调色预设或 OBS 场景时也会自动叠加柔和的 2.5D 视差呼吸与当前转场特效",
		   "When enabled, lighting preset & OBS scene switches play a synchronized 2.5D parallax transition pulse"));

	lay->addWidget(trans_card);

	// --- 卡片 3：16:9 可视取景器与精细微调 ---
	auto *frame_card = new StudioCard(
		LQ("🎯 可视取景器与构图微调", "🎯 Live Viewfinder & Framing"),
		LQ("直接在下方 16:9 取景框内拖拽平移、滚轮放大、双击丝滑回全景；紫色虚线代表背景视差、粉色虚线代表前景视差。",
		   "Drag inside the 16:9 viewfinder to pan, scroll wheel to zoom, double-click to reset to Wide. Indigo = BG parallax, Pink = FG parallax."));
	auto *fc = frame_card->bodyLayout();

	cam_framing_widget_ = new CameraFramingWidget();
	fc->addWidget(cam_framing_widget_);

	connect(cam_framing_widget_, &CameraFramingWidget::framingChanged, this, [this](float px, float py, float zm) {
		if (syncing_ui_)
			return;
		beginContinuousUndo();
		working_params_.cam_enabled = true;
		working_params_.cam_pan_x = px;
		working_params_.cam_pan_y = py;
		working_params_.cam_zoom = zm;
		syncWidgetsFromParams(working_params_, cam_framing_widget_);
		pushUiParamsToFilter(false, false);
		scheduleDebouncedPersist();
	});
	connect(cam_framing_widget_, &CameraFramingWidget::framingFinished, this, [this]() {
		if (syncing_ui_)
			return;
		pushUiParamsToFilter(false, true);
	});
	connect(cam_framing_widget_, &CameraFramingWidget::resetRequested, this, &OpticsDock::onResetCameraWideClicked);

	addFloatSlider(
		fc, LQ("🔍 镜头缩放", "🔍 Zoom"), 0.85f, 2.40f, 2, [](const FxParams &p) { return p.cam_zoom; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_zoom = v;
		},
		LQ("拉近特写或微微拉远，背景会自动微过扫确保永不露黑边（双击回 1.00×）",
		   "Dolly in/out; BG auto-overscans so black corners never appear (double-click resets to 1.00x)"),
		"×");

	addFloatSlider(
		fc, LQ("↔ 水平取景", "↔ Pan X"), -0.45f, 0.45f, 2, [](const FxParams &p) { return p.cam_pan_x; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_pan_x = v;
		},
		LQ("正值镜头右移（人物居左，适合右侧放弹幕/游戏），负值镜头左移（双击归零）",
		   "Positive moves viewfinder right (avatar sits on left third); negative moves left (double-click resets)"));

	addFloatSlider(
		fc, LQ("↕ 垂直取景", "↕ Pan Y"), -0.45f, 0.45f, 2, [](const FxParams &p) { return p.cam_pan_y; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_pan_y = v;
		},
		LQ("负值向上移取景框对准脸部特写，正值向下移展示下半身（双击归零）",
		   "Negative frames higher toward the face for close-ups; positive frames lower (double-click resets)"));

	addFloatSlider(
		fc, LQ("↻ 荷兰倾角", "↻ Roll"), -15.0f, 15.0f, 1, [](const FxParams &p) { return p.cam_roll_deg; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_roll_deg = v;
		},
		LQ("轻微倾角（±2°~4°）即可拍出极具张力的动漫特写镜头，长宽比自动校正不拉伸（双击归零）",
		   "Subtle Dutch tilt (±2°–4°) adds anime drama with aspect-corrected rotation (double-click resets)"),
		"°");

	addFloatSlider(
		fc, LQ("📷 联动虚化", "📷 Rack Focus"), -8.0f, 24.0f, 1, [](const FxParams &p) { return p.cam_dof_rack; },
		[](FxParams &p, float v) {
			p.cam_enabled = true;
			p.cam_dof_rack = v;
		},
		LQ("叠加在背景虚化上的机位抽焦增量：切特写时自动加深背景光圈虚化，切回全景自动变清晰",
		   "Extra optical bokeh delta for this shot: deepens BG blur on Close-Up and sharpens back on Wide"),
		" px");

	lay->addWidget(frame_card);
	lay->addStretch(1);
	return make_responsive_scroll(page);
}

void OpticsDock::refreshCameraShots()
{
	if (!camera_shot_grid_)
		return;
	while (QLayoutItem *it = camera_shot_grid_->takeAt(0)) {
		if (QWidget *w = it->widget())
			delete w;
		delete it;
	}
	camera_shot_cards_.clear();

	const auto &shots = PresetManager::instance().camera_shots();
	for (size_t i = 0; i < shots.size(); ++i) {
		const auto &s = shots[i];
		QString title = QString::fromStdString(PresetManager::localized_shot_name(s));
		QString meta = QString("%1×").arg(s.zoom, 0, 'f', 2);
		if (std::abs(s.pan_x) >= 0.03f)
			meta += (s.pan_x > 0.0f) ? " · L" : " · R";
		if (std::abs(s.roll_deg) >= 0.3f)
			meta += QString(" · %1°").arg(s.roll_deg, 0, 'f', 1);
		if (std::abs(s.dof_rack) >= 0.5f)
			meta += QString(" · %1%2px").arg(s.dof_rack > 0 ? "+" : "").arg(s.dof_rack, 0, 'f', 0);
		static const char *kMotionIcons[] = {"", " · ↔", " · ↕", " · 🔍", " · 🌀", " · ↻", " · 🔄", " · 🎞"};
		if (s.motion_mode >= 1 && s.motion_mode <= 7)
			meta += QString::fromUtf8(kMotionIcons[s.motion_mode]);
		if (!s.linked_preset_id.empty())
			meta += " · 🎨";

		int hk_slot = (i < 6) ? static_cast<int>(i + 1) : 0;
		auto *card = new CameraShotCardButton(QString::fromStdString(s.id), title, meta, hk_slot);
		connect(card, &CameraShotCardButton::clicked, this, &OpticsDock::onCameraShotCardClicked);
		camera_shot_grid_->addWidget(card, static_cast<int>(i / 2), static_cast<int>(i % 2));
		camera_shot_cards_.push_back(card);
	}
	updateCameraShotSelection();
}

void OpticsDock::updateCameraShotSelection()
{
	const QString cur = QString::fromStdString(working_params_.active_camera_shot_id);
	for (auto *card : camera_shot_cards_) {
		card->setSelected(!cur.isEmpty() && card->shotId() == cur);
	}
}

void OpticsDock::refreshAudioSources()
{
	if (!cam_beat_audio_combo_)
		return;

	const std::string desired =
		working_params_.cam_beat_audio_source.empty() ? "__TRACK_0__" : working_params_.cam_beat_audio_source;

	cam_beat_audio_combo_->blockSignals(true);
	cam_beat_audio_combo_->clear();

	cam_beat_audio_combo_->addItem(LQ("🎚️ OBS 混音轨 1（主混音）", "🎚️ OBS Track 1 (Master)"), "__TRACK_0__");
	for (int t = 1; t < MAX_AUDIO_MIXES; ++t) {
		cam_beat_audio_combo_->addItem(LQ("🎚️ OBS 混音轨 %1", "🎚️ OBS Track %1").arg(t + 1),
					       QString("__TRACK_%1__").arg(t));
	}

	const auto sources = BeatDetector::list_obs_audio_sources();
	for (const auto &nm : sources) {
		const QString qn = QString::fromStdString(nm);
		cam_beat_audio_combo_->addItem(QString::fromUtf8("🔊 ") + qn, qn);
	}

	int idx = cam_beat_audio_combo_->findData(QString::fromStdString(desired));
	if (idx < 0) {
		const QString qd = QString::fromStdString(desired);
		cam_beat_audio_combo_->addItem(LQ("🔊 %1（离线）", "🔊 %1 (Offline)").arg(qd), qd);
		idx = cam_beat_audio_combo_->count() - 1;
	}
	cam_beat_audio_combo_->setCurrentIndex(std::max(0, idx));
	cam_beat_audio_combo_->blockSignals(false);
}

void OpticsDock::updateBeatRuleHint()
{
	if (!cam_beat_rule_hint_)
		return;
	const int gs = std::clamp(working_params_.cam_beat_group_size, 1, 16);
	const int sg = std::clamp(working_params_.cam_beat_switch_groups, 1, 16);
	const int total = gs * sg;
	cam_beat_rule_hint_->setText(
		LQ("当前节奏：每 %1 个节拍组切换镜头（每组 %2 拍 = 共 %3 拍切一次）",
		   "Cut Rhythm: every %1 beat groups (%2 beats/group = %3 beats per cut)")
			.arg(sg)
			.arg(gs)
			.arg(total));
}

void OpticsDock::updateBeatMonitor()
{
	if (!isVisible() || !active_handle_)
		return;

	const bool on_cam_tab = (pages_stack_ && pages_stack_->currentIndex() == 1);
	if (!on_cam_tab && !working_params_.cam_beat_enabled)
		return;

	BeatTelemetry tel{};
	std::string live_shot_id;
	if (!AnimeFilter::get_instance_beat_telemetry(active_handle_, tel, live_shot_id))
		return;

	if (on_cam_tab && cam_beat_monitor_) {
		cam_beat_monitor_->setTelemetry(tel);
	}

	// Keep active shot card & 16:9 viewfinder synced when beat detector auto-cuts to a new shot
	if (!live_shot_id.empty() && live_shot_id != working_params_.active_camera_shot_id && !pending_undo_) {
		FxParams live_p{};
		if (AnimeFilter::get_instance_params(active_handle_, live_p)) {
			working_params_.cam_enabled = live_p.cam_enabled;
			working_params_.cam_pan_x = live_p.cam_pan_x;
			working_params_.cam_pan_y = live_p.cam_pan_y;
			working_params_.cam_zoom = live_p.cam_zoom;
			working_params_.cam_roll_deg = live_p.cam_roll_deg;
			working_params_.cam_parallax = live_p.cam_parallax;
			working_params_.cam_dof_rack = live_p.cam_dof_rack;
			working_params_.cam_handheld = live_p.cam_handheld;
			working_params_.cam_motion_mode = live_p.cam_motion_mode;
			working_params_.cam_motion_speed = live_p.cam_motion_speed;
			working_params_.cam_motion_amp = live_p.cam_motion_amp;
			working_params_.active_camera_shot_id = live_p.active_camera_shot_id;
			syncWidgetsFromParams(working_params_);
		}
	}
}

void OpticsDock::applyCameraShotToHandle(void *handle, const CameraShot &shot, bool is_active_ui, bool record_undo)
{
	if (!handle)
		return;
	if (is_active_ui && handle == active_handle_) {
		if (record_undo)
			recordUndoPoint();
		working_params_.cam_enabled = true;
		working_params_.cam_pan_x = std::clamp(shot.pan_x, -0.45f, 0.45f);
		working_params_.cam_pan_y = std::clamp(shot.pan_y, -0.45f, 0.45f);
		working_params_.cam_zoom = std::clamp(shot.zoom, 0.85f, 2.40f);
		working_params_.cam_roll_deg = std::clamp(shot.roll_deg, -15.0f, 15.0f);
		working_params_.cam_parallax = std::clamp(shot.parallax, 0.0f, 1.60f);
		working_params_.cam_dof_rack = std::clamp(shot.dof_rack, -8.0f, 24.0f);
		working_params_.cam_handheld = std::clamp(shot.handheld, 0.0f, 1.0f);
		working_params_.cam_motion_mode = std::clamp(shot.motion_mode, 0, 7);
		working_params_.cam_motion_speed = std::clamp(shot.motion_speed, -2.0f, 2.0f);
		working_params_.cam_motion_amp = std::clamp(shot.motion_amp, 0.0f, 1.50f);
		working_params_.active_camera_shot_id = shot.id;
		syncWidgetsFromParams(working_params_);
	}

	AnimeFilter::apply_camera_shot(handle, shot, true);

	// Optional linked lighting preset: seamlessly morphs lighting + assets alongside the camera move!
	if (!shot.linked_preset_id.empty()) {
		if (const PresetEntry *entry = PresetManager::instance().find_by_id(shot.linked_preset_id)) {
			const bool allow_assets = auto_load_assets_toggle_ ? auto_load_assets_toggle_->isChecked() : true;
			applyPresetToHandle(handle, *entry, is_active_ui && handle == active_handle_, allow_assets,
					    false, true);
		}
	}
}

void OpticsDock::onCameraShotCardClicked(const QString &shot_id)
{
	if (!active_handle_)
		return;
	const CameraShot *shot = PresetManager::instance().find_camera_shot_by_id(shot_id.toStdString());
	if (!shot)
		return;
	applyCameraShotToHandle(active_handle_, *shot, true, true);
}

void OpticsDock::triggerCameraShotHotkey(int slot)
{
	// Target the active OBS scene's RabbitFX filter first, falling back to the Dock's selected instance
	void *target = nullptr;
	obs_source_t *cur_sc = obs_frontend_get_current_scene();
	if (cur_sc) {
		target = AnimeFilter::find_filter_for_scene(cur_sc);
		obs_source_release(cur_sc);
	}
	if (!target)
		target = active_handle_;
	if (!target) {
		auto insts = AnimeFilter::list_instances();
		if (!insts.empty())
			target = insts.front().handle;
	}
	if (!target)
		return;

	const bool is_active = (target == active_handle_);
	if (slot <= 0) {
		CameraShot wide{};
		wide.id = "shot_wide";
		wide.name = L("全景机位", "Wide Shot");
		wide.pan_x = 0.0f;
		wide.pan_y = 0.0f;
		wide.zoom = 1.0f;
		wide.roll_deg = 0.0f;
		FxParams cur_p{};
		if (AnimeFilter::get_instance_params(target, cur_p))
			wide.parallax = cur_p.cam_parallax;
		applyCameraShotToHandle(target, wide, is_active, false);
		return;
	}

	const CameraShot *shot = PresetManager::instance().camera_shot_at(static_cast<size_t>(slot - 1));
	if (!shot)
		return;
	applyCameraShotToHandle(target, *shot, is_active, false);
}

void OpticsDock::onSaveCameraShotClicked()
{
	bool ok = false;
	QString name = QInputDialog::getText(this, LQ("保存镜头机位", "Save Camera Shot"),
					     LQ("请输入机位名称（例如：唱歌特写 / 聊天右侧）：",
						"Enter shot name (e.g. Singing Close-Up / Chat Right):"),
					     QLineEdit::Normal, LQ("自定义机位", "Custom Shot"), &ok);
	if (!ok || name.trimmed().isEmpty())
		return;

	std::string linked_pid;
	if (!working_params_.active_preset_id.empty()) {
		if (const PresetEntry *pe = PresetManager::instance().find_by_id(working_params_.active_preset_id)) {
			auto ans = QMessageBox::question(
				this, LQ("联动灯光预设？", "Link Lighting Preset?"),
				LQ("是否将当前光影预设【%1】绑定到此机位？\n选「是」后，切换到该机位时会自动同步切换灯光预设。",
				   "Link current lighting preset [%1] to this camera shot?\n"
				   "If Yes, switching to this shot will also morph to that lighting preset.")
					.arg(QString::fromStdString(pe->name)),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
			if (ans == QMessageBox::Yes)
				linked_pid = pe->id;
		}
	}

	auto shots = PresetManager::instance().camera_shots();
	CameraShot s;
	QString safe_id = name.trimmed().toLower().replace(QRegularExpression("[^a-z0-9\\x{4e00}-\\x{9fff}]+"), "_");
	if (safe_id.isEmpty())
		safe_id = "shot";
	s.id = "shot_user_" + safe_id.toStdString() + "_" + std::to_string(shots.size() + 1);
	s.name = name.trimmed().toStdString();
	s.pan_x = working_params_.cam_pan_x;
	s.pan_y = working_params_.cam_pan_y;
	s.zoom = working_params_.cam_zoom;
	s.roll_deg = working_params_.cam_roll_deg;
	s.parallax = working_params_.cam_parallax;
	s.dof_rack = working_params_.cam_dof_rack;
	s.handheld = working_params_.cam_handheld;
	s.motion_mode = working_params_.cam_motion_mode;
	s.motion_speed = working_params_.cam_motion_speed;
	s.motion_amp = working_params_.cam_motion_amp;
	s.linked_preset_id = linked_pid;
	shots.push_back(s);
	PresetManager::instance().save_camera_shots(shots);

	working_params_.active_camera_shot_id = s.id;
	refreshCameraShots();
	pushUiParamsToFilter(false, true);
}

void OpticsDock::onUpdateCameraShotClicked()
{
	if (working_params_.active_camera_shot_id.empty()) {
		onSaveCameraShotClicked();
		return;
	}
	auto shots = PresetManager::instance().camera_shots();
	bool found = false;
	QString updated_name;
	for (auto &s : shots) {
		if (s.id == working_params_.active_camera_shot_id) {
			s.pan_x = working_params_.cam_pan_x;
			s.pan_y = working_params_.cam_pan_y;
			s.zoom = working_params_.cam_zoom;
			s.roll_deg = working_params_.cam_roll_deg;
			s.parallax = working_params_.cam_parallax;
			s.dof_rack = working_params_.cam_dof_rack;
			s.handheld = working_params_.cam_handheld;
			s.motion_mode = working_params_.cam_motion_mode;
			s.motion_speed = working_params_.cam_motion_speed;
			s.motion_amp = working_params_.cam_motion_amp;
			updated_name = QString::fromStdString(PresetManager::localized_shot_name(s));
			found = true;
			break;
		}
	}
	if (!found) {
		onSaveCameraShotClicked();
		return;
	}
	PresetManager::instance().save_camera_shots(shots);
	refreshCameraShots();
	pushUiParamsToFilter(false, true);
	QMessageBox::information(
		this, "RabbitFX",
		LQ("已更新机位【%1】的构图与持续运镜设置。", "Updated framing & continuous motion for shot [%1].")
			.arg(updated_name));
}

void OpticsDock::onResetCameraWideClicked()
{
	if (!active_handle_)
		return;
	CameraShot wide{};
	wide.id = "shot_wide";
	wide.name = L("全景机位", "Wide Shot");
	wide.pan_x = 0.0f;
	wide.pan_y = 0.0f;
	wide.zoom = 1.0f;
	wide.roll_deg = 0.0f;
	wide.parallax = working_params_.cam_parallax;
	wide.dof_rack = 0.0f;
	wide.handheld = 0.0f;
	applyCameraShotToHandle(active_handle_, wide, true, true);
}

void OpticsDock::onDeleteCameraShotClicked()
{
	if (working_params_.active_camera_shot_id.empty()) {
		QMessageBox::information(this, "RabbitFX",
					 LQ("请先点选一个要删除的镜头机位卡片。",
					    "Please click a camera shot card first to select it for deletion."));
		return;
	}
	auto shots = PresetManager::instance().camera_shots();
	if (shots.size() <= 1) {
		QMessageBox::information(this, "RabbitFX",
					 LQ("至少需要保留 1 个机位；若需重置请点「默认」。",
					    "At least 1 camera shot must remain. Click Reset to restore defaults."));
		return;
	}
	const std::string target_id = working_params_.active_camera_shot_id;
	shots.erase(std::remove_if(shots.begin(), shots.end(),
				   [&](const CameraShot &s) { return s.id == target_id; }),
		    shots.end());
	PresetManager::instance().save_camera_shots(shots);
	working_params_.active_camera_shot_id.clear();
	refreshCameraShots();
}

void OpticsDock::onResetDefaultCameraShotsClicked()
{
	auto ans = QMessageBox::question(this, LQ("恢复默认机位", "Restore Default Shots"),
					 LQ("确定要将镜头机位列表恢复为内置的 6 个经典机位吗？",
					    "Restore the 6 built-in VTuber cinema camera shots?"),
					 QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (ans != QMessageBox::Yes)
		return;
	PresetManager::instance().reset_default_camera_shots();
	refreshCameraShots();
}

// =============================================================================
// Tab 3: 精细调光（响应式主光源方向盘 + 7 个简短图标折叠卡片）
// =============================================================================
QWidget *OpticsDock::buildFineTuneTab()
{
	auto *content = new QWidget();
	auto *lay = new QVBoxLayout(content);
	lay->setContentsMargins(0, 2, 2, 12);
	lay->setSpacing(8);

	// --- 全局主光源方向盘卡片 ---
	auto *rig_card = new StudioCard(
		LQ("☀️ 主光源", "☀️ Master Key Light"),
		LQ("拖动圆盘里的小太阳，全画面的发丝逆光、人物阴影和投影方向都会跟着实时转动。",
		   "Drag the sun handle on the dial to rotate rim light, character shading, cast shadow, and god rays together."));
	auto *rig_host = new QWidget();
	rig_host->setStyleSheet("background: transparent;");
	rig_layout_ = new QBoxLayout(QBoxLayout::LeftToRight, rig_host);
	rig_layout_->setContentsMargins(0, 2, 0, 0);
	rig_layout_->setSpacing(10);

	light_dial_ = new LightDialWidget();
	light_dial_->setFixedSize(124, 124);
	rig_layout_->addWidget(light_dial_, 0, Qt::AlignVCenter);

	auto *rig_right = new QWidget();
	rig_right->setStyleSheet("background: transparent;");
	auto *rig_rlay = new QVBoxLayout(rig_right);
	rig_rlay->setContentsMargins(0, 0, 0, 0);
	rig_rlay->setSpacing(6);
	addColorRow(
		rig_rlay, LQ("☀️ 主光色", "☀️ Key Color"), [](const FxParams &p) { return p.light_color; },
		[](FxParams &p, const Color3 &c) { p.light_color = c; },
		LQ("暖阳、冷月或霓虹主灯色，点吸色直接从背景取色", "Primary light color — pick directly from your background"));
	addColorRow(
		rig_rlay, LQ("🌑 阴影色", "🌑 Shadow Color"), [](const FxParams &p) { return p.shadow_color; },
		[](FxParams &p, const Color3 &c) { p.shadow_color = c; },
		LQ("暗处带一点背景底色，画面更深邃不会发灰", "Subtle background color in shadows for rich, non-muddy depth"));
	addFloatSlider(
		rig_rlay, LQ("🧭 光照方向", "🧭 Light Angle"), 0.0f, 360.0f, 0,
		[](const FxParams &p) { return p.light_angle_deg; },
		[](FxParams &p, float v) { p.light_angle_deg = v; },
		LQ("0° 光从右边来，90° 从头顶照下，180° 从左边来", "0° right, 90° top, 180° left"), "°");
	addFloatSlider(
		rig_rlay, LQ("📐 照射范围", "📐 Light Spread"), 0.1f, 1.0f, 2,
		[](const FxParams &p) { return p.light_elevation; },
		[](FxParams &p, float v) { p.light_elevation = v; },
		LQ("控制主光洒满画面的面积大小", "Controls how broadly the key light falls across the frame"));
	rig_layout_->addWidget(rig_right, 1);
	rig_card->bodyLayout()->addWidget(rig_host);
	lay->addWidget(rig_card);

	connect(light_dial_, &LightDialWidget::lightChanged, this, [this](float ang, float elev) {
		if (syncing_ui_)
			return;
		beginContinuousUndo();
		working_params_.light_angle_deg = ang;
		working_params_.light_elevation = elev;
		syncWidgetsFromParams(working_params_, light_dial_);
		pushUiParamsToFilter(false, true);
	});

	// --- 手风琴 1：明暗与焦光 ---
	auto *sec1 = new CollapsibleCard(
		LQ("🌗 明暗与焦光", "🌗 Light Sculpture"), true,
		LQ("压暗四周、留亮主角脸部，再给人物背光侧加一点立体阴影，2D 立刻有空间感。",
		   "Dim surroundings, keep the character's face luminous, and sculpt directional 3D shading."));
	auto *l1 = sec1->bodyLayout();
	addBoolToggle(
		l1, LQ("🌗 开启明暗立体", "🌗 Enable Sculpture"), [](const FxParams &p) { return p.sculpture_enabled; },
		[](FxParams &p, bool v) { p.sculpture_enabled = v; },
		LQ("总开关：关闭后恢复原本平光，不再压暗背景或打立体影", "Master switch for ambient dimming & directional shading"));
	addFloatSlider(
		l1, LQ("👤 人物亮度", "👤 Character Exp"), -2.0f, 1.0f, 2,
		[](const FxParams &p) { return p.char_exposure; },
		[](FxParams &p, float v) { p.char_exposure = v; },
		LQ("单独调人物整体亮暗，太亮往左压", "Character-only exposure adjustment"), " EV");
	addFloatSlider(
		l1, LQ("🖼️ 背景亮度", "🖼️ Background Exp"), -2.5f, 1.0f, 2,
		[](const FxParams &p) { return p.bg_exposure; },
		[](FxParams &p, float v) { p.bg_exposure = v; },
		LQ("单独调背景整体亮暗，往左压更突出主角", "Background-only exposure adjustment"), " EV");
	addFloatSlider(
		l1, LQ("🌑 背景压暗", "🌑 BG Surround Dim"), 0.0f, 0.90f, 2,
		[](const FxParams &p) { return p.bg_ambient_dim; },
		[](FxParams &p, float v) { p.bg_ambient_dim = v; },
		LQ("只压暗亮区外围的背景，让中间主角自然跳出来", "Dims outer background while leaving the key pool bright"));
	addFloatSlider(
		l1, LQ("🌗 边缘压暗", "🌗 Char Edge Dim"), 0.0f, 0.85f, 2,
		[](const FxParams &p) { return p.char_ambient_dim; },
		[](FxParams &p, float v) { p.char_ambient_dim = v; },
		LQ("轻微压暗人物远离脸部的下半身/边缘，告别发飘贴图感", "Subtly darkens outer body edges to ground the avatar"));
	addFloatSlider(
		l1, LQ("🎭 立体阴影", "🎭 Directional Shade"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.char_dir_shade; },
		[](FxParams &p, float v) { p.char_dir_shade = v; },
		LQ("在人物背对主光的一侧压出自然暗面，更有 3D 立体感", "Soft directional shadow on the side facing away from key light"));
	addFloatSlider(
		l1, LQ("💡 脸部提亮", "💡 Face Key Pool"), 0.0f, 1.2f, 2,
		[](const FxParams &p) { return p.key_pool_strength; },
		[](FxParams &p, float v) { p.key_pool_strength = v; },
		LQ("保护脸部和胸口亮区，避免压暗背景时把脸压黑", "Keeps face & upper torso bright when surroundings dim"));
	addFloatSlider(
		l1, LQ("⭕ 亮区大小", "⭕ Pool Radius"), 0.20f, 1.20f, 2,
		[](const FxParams &p) { return p.key_pool_radius; },
		[](FxParams &p, float v) { p.key_pool_radius = v; },
		LQ("调大亮区照全身，调小只照亮头部和上半身", "Size of the soft focal light pool"));
	addFloatSlider(
		l1, LQ("↔️ 亮区左右", "↔️ Pool X"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.key_pool_x; },
		[](FxParams &p, float v) { p.key_pool_x = v; },
		LQ("把焦点亮区往左或往右移，对准你的皮套位置", "Horizontal center of the focal light pool"));
	addFloatSlider(
		l1, LQ("↕️ 亮区上下", "↕️ Pool Y"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.key_pool_y; },
		[](FxParams &p, float v) { p.key_pool_y = v; },
		LQ("把焦点亮区往上或往下移，对准脸部中心", "Vertical center of the focal light pool"));
	addFloatSlider(
		l1, LQ("🎨 暗部染彩", "🎨 Shadow Tint Depth"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.shadow_depth_tint; },
		[](FxParams &p, float v) { p.shadow_depth_tint = v; },
		LQ("控制阴影里带入多少暗部色调，越大电影色彩越浓", "Amount of shadow color infused into dark regions"));
	lay->addWidget(sec1);

	// --- 手风琴 2：人物融合 ---
	auto *sec2 = new CollapsibleCard(
		LQ("✨ 人物融合", "✨ Character Integration"), false,
		LQ("让背景光自然包住皮套边缘、打亮发丝并在身后投出影子，彻底消除抠图感。",
		   "Wraps background light around edges, adds directional hair rim light, and casts a soft backdrop shadow."));
	auto *l2 = sec2->bodyLayout();
	addBoolToggle(
		l2, LQ("✨ 开启人物融合", "✨ Enable Integration"), [](const FxParams &p) { return p.integration_enabled; },
		[](FxParams &p, bool v) { p.integration_enabled = v; },
		LQ("总开关：控制包光、发丝逆光、柔化黑线与人物落影", "Master switch for light wrap, rim light, color-trace & cast shadow"));
	addFloatSlider(
		l2, LQ("🌈 边缘包光", "🌈 Light Wrap"), 0.0f, 1.6f, 2,
		[](const FxParams &p) { return p.light_wrap_strength; },
		[](FxParams &p, float v) { p.light_wrap_strength = v; },
		LQ("让背景亮光轻轻漫过人物边缘，消除生硬的抠图切边", "Spills background luminance softly over character edges"));
	addFloatSlider(
		l2, LQ("📏 包光宽度", "📏 Wrap Width"), 2.0f, 45.0f, 1,
		[](const FxParams &p) { return p.light_wrap_width; },
		[](FxParams &p, float v) { p.light_wrap_width = v; },
		LQ("背景光往人物里面渗入的宽窄（像素）", "Pixel spread of edge light wrap"));
	addFloatSlider(
		l2, LQ("🎨 跟随背景色", "🎨 Wrap BG Tint"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.light_wrap_bg_tint; },
		[](FxParams &p, float v) { p.light_wrap_bg_tint = v; },
		LQ("拉高则包光自动吸背景颜色，拉低则按主光颜色", "Higher samples live background colors; lower uses Key Color"));
	addFloatSlider(
		l2, LQ("⚡ 发丝逆光", "⚡ Rim Light"), 0.0f, 2.2f, 2,
		[](const FxParams &p) { return p.rim_strength; },
		[](FxParams &p, float v) { p.rim_strength = v; },
		LQ("在靠近主光的一侧头发和肩膀打出闪亮轮廓线", "Directional rim highlight along hair and shoulders"));
	addFloatSlider(
		l2, LQ("📏 逆光宽度", "📏 Rim Width"), 1.0f, 22.0f, 1, [](const FxParams &p) { return p.rim_width; },
		[](FxParams &p, float v) { p.rim_width = v; },
		LQ("发丝逆光亮边的粗细", "Thickness of the rim highlight edge"));
	addFloatSlider(
		l2, LQ("🌫️ 逆光柔和度", "🌫️ Rim Softness"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.rim_softness; },
		[](FxParams &p, float v) { p.rim_softness = v; },
		LQ("往左是锋利二次元硬边逆光，往右晕开成奶油般柔和羽化光边",
		   "Left = crisp anime cel edge; Right = creamy feathered studio rim glow"));
	addFloatSlider(
		l2, LQ("💧 逆光透明度", "💧 Rim Opacity"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.rim_opacity; },
		[](FxParams &p, float v) { p.rim_opacity = v; },
		LQ("像 PS 图层不透明度一样调逆光浓淡，拉低让逆光半透明自然透出头发细节",
		   "Layer-style opacity blend for the rim highlight without changing its width or feathering"));
	addFloatSlider(
		l2, LQ("💡 随背景变亮", "💡 Rim BG Modulate"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.rim_bg_modulate; },
		[](FxParams &p, float v) { p.rim_bg_modulate = v; },
		LQ("身后有窗户/亮灯时逆光自动变强，暗处自动变柔", "Boosts rim light against bright windows/lights, softens in darkness"));
	addBoolToggle(
		l2, LQ("🔗 逆光跟主光", "🔗 Rim Uses Key Color"),
		[](const FxParams &p) { return p.rim_use_master_light; },
		[](FxParams &p, bool v) { p.rim_use_master_light = v; },
		LQ("打开后逆光自动用主光颜色，关闭可单独挑颜色", "Follows Master Key Light color; turn off for a custom rim tint"));
	addColorRow(
		l2, LQ("🎨 逆光颜色", "🎨 Custom Rim Color"), [](const FxParams &p) { return p.rim_color; },
		[](FxParams &p, const Color3 &c) { p.rim_color = c; },
		LQ("关闭「逆光跟主光」时生效的专属发丝亮边颜色", "Custom rim highlight color when decoupled from Master Key"));
	addFloatSlider(
		l2, LQ("✏️ 柔化黑线", "✏️ Line Color-Trace"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.color_trace_strength; },
		[](FxParams &p, float v) { p.color_trace_strength = v; },
		LQ("把立绘死黑描边柔和染成周围发色/肤色，更有番剧质感", "Softly tints harsh black anime lineart into nearby hair/skin tones"));
	addFloatSlider(
		l2, LQ("🫧 边缘羽化", "🫧 Edge Soften"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.edge_soften; },
		[](FxParams &p, float v) { p.edge_soften = v; },
		LQ("轻微柔化人物最外圈锯齿边缘，减少硬边感", "Subtly feathers outer cutout edges to reduce aliasing"));
	addFloatSlider(
		l2, LQ("🪞 吸环境色", "🪞 Ambient Color Match"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.bg_color_match; },
		[](FxParams &p, float v) { p.bg_color_match = v; },
		LQ("让人物整体轻微沾上背景环境反光，色调更统一", "Subtly blends ambient background bounce color onto the character"));
	addFloatSlider(
		l2, LQ("👤 人物投影", "👤 Cast Shadow"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.cast_shadow_strength; },
		[](FxParams &p, float v) { p.cast_shadow_strength = v; },
		LQ("在背后墙面/幕布投出人物影子，真实感翻倍", "Projects a soft anime backdrop shadow behind the character"));
	addFloatSlider(
		l2, LQ("📏 投影距离", "📏 Shadow Offset"), 0.0f, 70.0f, 1,
		[](const FxParams &p) { return p.cast_shadow_offset; },
		[](FxParams &p, float v) { p.cast_shadow_offset = v; },
		LQ("影子离人物多远：越小像贴墙，越大像站在空旷房间里", "Distance between character and projected backdrop shadow"));
	lay->addWidget(sec2);

	// --- 手风琴 3：辉光与氛围 ---
	auto *sec3 = new CollapsibleCard(
		LQ("💫 辉光与氛围", "💫 Glow & Atmosphere"), false,
		LQ("给画面加上动漫电影般的高光发散、柔焦质感、胶片红边、光束与空气浮尘。",
		   "Adds anime bloom, Black Pro-Mist diffusion, film halation, dual color para, volumetric rays, and dust."));
	auto *l3 = sec3->bodyLayout();
	addBoolToggle(
		l3, LQ("💫 开启辉光氛围", "💫 Enable Glow & Atmos"), [](const FxParams &p) { return p.light_fx_enabled; },
		[](FxParams &p, bool v) { p.light_fx_enabled = v; },
		LQ("总开关：控制发光、柔焦、色片渐变、光束和微尘", "Master switch for bloom, diffusion, halation, rays & dust"));
	addFloatSlider(
		l3, LQ("🌟 高光发光", "🌟 Bloom"), 0.0f, 2.0f, 2, [](const FxParams &p) { return p.bloom_strength; },
		[](FxParams &p, float v) { p.bloom_strength = v; },
		LQ("让灯光、发丝和亮部自然往外散发光晕", "Multi-scale HDR glow around highlights and lights"));
	addFloatSlider(
		l3, LQ("🛡️ 防炸脸门槛", "🛡️ Bloom Threshold"), 0.15f, 1.20f, 2,
		[](const FxParams &p) { return p.bloom_threshold; },
		[](FxParams &p, float v) { p.bloom_threshold = v; },
		LQ("往右拉高可只让最亮高光发光，白发和脸部绝不过曝", "Raise to keep white hair and skin crisp without blowing out"));
	addFloatSlider(
		l3, LQ("☁️ 空气大光晕", "☁️ Wide Veil"), 0.0f, 2.0f, 2,
		[](const FxParams &p) { return p.bloom_wide_veil; },
		[](FxParams &p, float v) { p.bloom_wide_veil = v; },
		LQ("拉高会让光晕铺得更广更梦幻；想画面通透就往左拉低", "Wide atmospheric light veil; lower for crisper clarity"));
	addFloatSlider(
		l3, LQ("🎨 光晕染彩", "🎨 Bloom Tint"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.bloom_tint_strength; },
		[](FxParams &p, float v) { p.bloom_tint_strength = v; },
		LQ("给发出的高光晕染上一层氛围色（如粉/金/冰蓝）", "Tints highlight bloom with a mood color"));
	addColorRow(
		l3, LQ("🎨 光晕颜色", "🎨 Bloom Color"), [](const FxParams &p) { return p.bloom_tint_color; },
		[](FxParams &p, const Color3 &c) { p.bloom_tint_color = c; },
		LQ("发光光晕自带的梦幻色调", "Color tint applied to highlight glow"));
	addFloatSlider(
		l3, LQ("🌸 柔焦质感", "🌸 Anime Diffusion"), 0.0f, 1.2f, 2,
		[](const FxParams &p) { return p.diffusion_strength; },
		[](FxParams &p, float v) { p.diffusion_strength = v; },
		LQ("像镜头前装了黑柔滤镜，线条变软更有梦幻日系感", "Black Pro-Mist optical softness for dreamy anime rendering"));
	addFloatSlider(
		l3, LQ("🖤 柔光立体", "🖤 Soft-Light Depth"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.diffusion_softlight; },
		[](FxParams &p, float v) { p.diffusion_softlight = v; },
		LQ("在柔光同时加深暗部层次，让画面高级不发灰", "Preserves dark contrast during diffusion to avoid haze"));
	addFloatSlider(
		l3, LQ("😊 人脸防糊", "😊 Face Clarity Guard"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.face_guard_strength; },
		[](FxParams &p, float v) { p.face_guard_strength = v; },
		LQ("拉高可保护眼睛和五官清晰锐利，不让柔光糊住脸", "Protects character eyes and facial details from softening"));
	addFloatSlider(
		l3, LQ("🔴 胶片红边", "🔴 Film Halation"), 0.0f, 1.6f, 2,
		[](const FxParams &p) { return p.halation_strength; },
		[](FxParams &p, float v) { p.halation_strength = v; },
		LQ("经典电影胶片在亮暗交界处泛出的暖红光晕", "35mm film red-orange edge bleed around bright highlights"));
	addColorRow(
		l3, LQ("🎨 红边颜色", "🎨 Halation Color"), [](const FxParams &p) { return p.halation_color; },
		[](FxParams &p, const Color3 &c) { p.halation_color = c; },
		LQ("胶片晕边的颜色（经典胶片为暖橙红）", "Color of film halation fringe (classic warm red-orange)"));
	addFloatSlider(
		l3, LQ("🌅 主光暖渐变", "🌅 Warm Para Wash"), 0.0f, 1.2f, 2,
		[](const FxParams &p) { return p.para_warm_strength; },
		[](FxParams &p, float v) { p.para_warm_strength = v; },
		LQ("在靠近主光的一边铺上一层柔和暖色氛围渐变", "Warm directional anime color-para wash on the key-light side"));
	addFloatSlider(
		l3, LQ("🌃 背光冷渐变", "🌃 Cool Para Wash"), 0.0f, 1.2f, 2,
		[](const FxParams &p) { return p.para_cool_strength; },
		[](FxParams &p, float v) { p.para_cool_strength = v; },
		LQ("在背对主光的另一边压出一层冷色暗影渐变", "Cool directional shadow wash opposite the key light"));
	addFloatSlider(
		l3, LQ("🌤️ 耶稣光束", "🌤️ God Rays"), 0.0f, 1.4f, 2,
		[](const FxParams &p) { return p.god_rays_strength; },
		[](FxParams &p, float v) { p.god_rays_strength = v; },
		LQ("顺着主光方向斜射进画面的柔和体积光线", "Volumetric light shafts angled along the Master Key Light"));
	addFloatSlider(
		l3, LQ("✨ 后景浮尘", "✨ Back Dust"), 0.0f, 1.5f, 2,
		[](const FxParams &p) { return p.dust_back_strength; },
		[](FxParams &p, float v) { p.dust_back_strength = v; },
		LQ("飘在人物身后的微光灰尘颗粒，增加空气感", "Subtle floating dust motes behind the character"));
	addFloatSlider(
		l3, LQ("✨ 前景光点", "✨ Front Bokeh Dust"), 0.0f, 1.5f, 2,
		[](const FxParams &p) { return p.dust_front_strength; },
		[](FxParams &p, float v) { p.dust_front_strength = v; },
		LQ("飘在镜头前的失焦大光点，增添电影景深感", "Soft out-of-focus particles drifting in front of the lens"));
	lay->addWidget(sec3);

	// --- 手风琴 4：光圈与调色 ---
	auto *sec4 = new CollapsibleCard(
		LQ("◎ 光圈与调色", "◎ Optics & Color Grade"), false,
		LQ("调节真实大光圈柔和虚化、暗角颗粒、电影对比度，还能导入专业 .cube 3D LUT 调色包。",
		   "Circular iris blur, optical vignette, film grain, cinema contrast, and .cube 3D LUT support."));
	auto *l4 = sec4->bodyLayout();
	addBoolToggle(
		l4, LQ("◎ 开启光圈模糊", "◎ Enable Aperture Blur"), [](const FxParams &p) { return p.depth_enabled; },
		[](FxParams &p, bool v) { p.depth_enabled = v; },
		LQ("总开关：控制背景光圈模糊、前景光圈模糊和景深薄雾", "Master switch for BG/FG aperture blur & aerial haze"));
	addFloatSlider(
		l4, LQ("🔵 背景光圈模糊", "🔵 BG Aperture Blur"), 0.0f, 36.0f, 1,
		[](const FxParams &p) { return p.bg_blur_radius; },
		[](FxParams &p, float v) { p.bg_blur_radius = v; },
		LQ("模拟大光圈相机的奶油般柔和虚化（无杂点），人物保持清晰",
		   "Creamy circular iris camera blur on the background while character stays sharp"));
	addFloatSlider(
		l4, LQ("⚪ 高光光斑感", "⚪ Highlight Bokeh"), 0.0f, 2.5f, 2,
		[](const FxParams &p) { return p.bg_bokeh_boost; },
		[](FxParams &p, float v) { p.bg_bokeh_boost = v; },
		LQ("让背景里的灯光和亮点虚化成圆润柔和的相机光斑", "Softly blooms bright background lights into circular iris discs"));
	addFloatSlider(
		l4, LQ("🟣 前景光圈模糊", "🟣 FG Aperture Blur"), 0.0f, 36.0f, 1,
		[](const FxParams &p) { return p.fg_blur_radius; },
		[](FxParams &p, float v) { p.fg_blur_radius = v; },
		LQ("把挡在人物前面的花瓣/装饰虚化成近景失焦感", "Defocuses foreground props/petals in front of the character"));
	addFloatSlider(
		l4, LQ("🌫️ 景深薄雾", "🌫️ Aerial Haze"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.aerial_haze_strength; },
		[](FxParams &p, float v) { p.aerial_haze_strength = v; },
		LQ("在人物和背景之间加一层淡淡空气雾，拉远空间距离", "Adds gentle atmospheric depth haze between character and background"));
	addColorRow(
		l4, LQ("🎨 薄雾颜色", "🎨 Haze Color"), [](const FxParams &p) { return p.aerial_haze_color; },
		[](FxParams &p, const Color3 &c) { p.aerial_haze_color = c; },
		LQ("景深空气薄雾的色调", "Color tint of the aerial depth haze"));

	addBoolToggle(
		l4, LQ("📷 开启镜头质感", "📷 Enable Lens Optics"), [](const FxParams &p) { return p.lens_enabled; },
		[](FxParams &p, bool v) { p.lens_enabled = v; },
		LQ("总开关：控制四周暗角、边缘色散与胶片颗粒", "Master switch for vignette, chromatic aberration & film grain"));
	addFloatSlider(
		l4, LQ("🕶️ 四周暗角", "🕶️ Vignette"), 0.0f, 0.9f, 2,
		[](const FxParams &p) { return p.vignette_strength; },
		[](FxParams &p, float v) { p.vignette_strength = v; },
		LQ("轻轻压暗画面四个角落，让注意力更集中", "Natural optical cos⁴ edge darkening to frame the subject"));
	addColorRow(
		l4, LQ("🎨 暗角颜色", "🎨 Vignette Color"), [](const FxParams &p) { return p.vignette_color; },
		[](FxParams &p, const Color3 &c) { p.vignette_color = c; },
		LQ("暗角压暗时的偏色（默认深黑蓝）", "Tint color for optical vignette corners"));
	addFloatSlider(
		l4, LQ("🌈 镜头彩边", "🌈 Chromatic Aberration"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.chromatic_aberration; },
		[](FxParams &p, float v) { p.chromatic_aberration = v; },
		LQ("画面最边缘微微错开红蓝边，模拟真实电影镜头（中间脸部受保护）",
		   "Subtle radial RGB fringing near frame edges (center face protected)"));
	addFloatSlider(
		l4, LQ("🎞️ 胶片颗粒", "🎞️ Film Grain"), 0.0f, 0.25f, 3,
		[](const FxParams &p) { return p.grain_strength; },
		[](FxParams &p, float v) { p.grain_strength = v; },
		LQ("细腻胶片质感，还能顺便消除直播压缩的色带断层", "Fine analog film texture that also reduces stream color banding"));
	addFloatSlider(
		l4, LQ("🔍 CAS 电影锐化", "🔍 CAS Sharpen"), 0.0f, 1.50f, 2,
		[](const FxParams &p) { return p.sharpen_strength; },
		[](FxParams &p, float v) { p.sharpen_strength = v; },
		LQ("AMD FidelityFX CAS 对比度自适应锐化：提升眼睛与线稿清晰度且绝不起白边（不受光学总开关限制）",
		   "Contrast-Adaptive Sharpening for crisp eyes & anime lineart with zero white halos"));

	addBoolToggle(
		l4, LQ("🎞️ 开启电影调色", "🎞️ Enable Color Grade"), [](const FxParams &p) { return p.color_enabled; },
		[](FxParams &p, bool v) { p.color_enabled = v; },
		LQ("总开关：控制整体亮度、电影对比度、色温与 3D LUT", "Master switch for exposure, contrast, temperature & 3D LUT"));
	addFloatSlider(
		l4, LQ("☀️ 整体亮度", "☀️ Exposure"), -1.5f, 1.5f, 2, [](const FxParams &p) { return p.exposure; },
		[](FxParams &p, float v) { p.exposure = v; },
		LQ("同时调亮或压暗整张成片", "Overall linear exposure adjustment"), " EV");
	addFloatSlider(
		l4, LQ("🌗 电影对比度", "🌗 Cinema Contrast"), 0.70f, 1.60f, 2,
		[](const FxParams &p) { return p.contrast; },
		[](FxParams &p, float v) { p.contrast = v; },
		LQ("往右拉让明暗更分明、更有电影大片质感", "Mid-gray (0.18) pivoted cinema contrast"));
	addFloatSlider(
		l4, LQ("⬛ 压黑去灰", "⬛ Black Crush"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.toe_crush; },
		[](FxParams &p, float v) { p.toe_crush = v; },
		LQ("觉得画面蒙了一层灰时往右拉，暗部立刻通透深邃", "Deepens muddy shadow blacks for a crisp, zero-gray look"));
	addFloatSlider(
		l4, LQ("🎨 鲜艳度", "🎨 Saturation"), 0.0f, 1.80f, 2, [](const FxParams &p) { return p.saturation; },
		[](FxParams &p, float v) { p.saturation = v; },
		LQ("调节色彩浓淡，往左淡雅日系，往右浓郁鲜艳", "Color vibrancy with automatic highlight protection"));
	addFloatSlider(
		l4, LQ("🌡️ 冷暖色温", "🌡️ Temperature"), -1.0f, 1.0f, 2,
		[](const FxParams &p) { return p.temperature; },
		[](FxParams &p, float v) { p.temperature = v; },
		LQ("往左偏清冷蓝调，往右偏夕阳暖黄", "Left = cool blue, Right = warm golden"));
	addFloatSlider(
		l4, LQ("🔆 防止过曝", "🔆 Filmic Roll-Off"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.filmic_rolloff; },
		[](FxParams &p, float v) { p.filmic_rolloff = v; },
		LQ("柔顺压住最亮的高光，避免白发和皮肤爆成死白", "Smooth filmic highlight compression to prevent harsh clipping"));
	addFloatSlider(
		l4, LQ("✨ 高光染彩", "✨ Highlight Tint"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.highlight_tint_strength; },
		[](FxParams &p, float v) { p.highlight_tint_strength = v; },
		LQ("给画面最亮的地方淡淡染上一层色调", "Subtle tinting applied only to bright highlight regions"));
	addColorRow(
		l4, LQ("🎨 高光颜色", "🎨 Highlight Color"), [](const FxParams &p) { return p.highlight_tint_color; },
		[](FxParams &p, const Color3 &c) { p.highlight_tint_color = c; },
		LQ("高光部分染上的暖金/樱粉等色调", "Color tint for highlight tones"));

	auto *lut_row = new QHBoxLayout();
	lut_row->setSpacing(5);
	lut_path_edit_ = new QLineEdit();
	lut_path_edit_->setReadOnly(true);
	lut_path_edit_->setMinimumWidth(0);
	lut_path_edit_->setPlaceholderText(LQ("🎞️ 导入 .cube 3D 调色包...", "🎞️ Load Adobe .cube 3D LUT..."));
	auto *lut_browse = new QPushButton(LQ("选择", "Load"));
	lut_browse->setFixedSize(46, 26);
	auto *lut_clear = new QPushButton(LQ("清除", "Clear"));
	lut_clear->setFixedSize(46, 26);
	lut_row->addWidget(lut_path_edit_, 1);
	lut_row->addWidget(lut_browse);
	lut_row->addWidget(lut_clear);
	l4->addLayout(lut_row);
	connect(lut_browse, &QPushButton::clicked, this, &OpticsDock::onBrowseLutClicked);
	connect(lut_clear, &QPushButton::clicked, this, &OpticsDock::onClearLutClicked);

	addFloatSlider(
		l4, LQ("🎞️ 调色包浓度", "🎞️ LUT Strength"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.lut_strength; },
		[](FxParams &p, float v) { p.lut_strength = v; },
		LQ("控制已导入 .cube 调色滤镜的浓淡程度", "Blend intensity of the loaded .cube 3D LUT"));
	lay->addWidget(sec4);

	// --- 手风琴 5：创意特效 ---
	auto *sec5 = new CollapsibleCard(
		LQ("📺 创意特效", "📺 Creative FX"), false,
		LQ("做出老电视机、广角鱼眼、赛博朋克故障花屏和全息扫描；弹幕点「免特效」不会跟着变形。",
		   "Retro CRT TV, 8mm fisheye, cyberpunk glitch, VHS wave & hologram sweep; mark chat 'No FX' to keep it clean."));
	auto *l5 = sec5->bodyLayout();
	addBoolToggle(
		l5, LQ("📺 开启创意特效", "📺 Enable Creative FX"),
		[](const FxParams &p) { return p.special_fx_enabled; },
		[](FxParams &p, bool v) { p.special_fx_enabled = v; },
		LQ("总开关：开启下方鱼眼、电视机、扫描线和故障波动", "Master switch for fisheye, CRT, scanlines & glitch"));
	addFloatSlider(
		l5, LQ("🐟 鱼眼镜头", "🐟 Fisheye Lens"), -1.0f, 1.0f, 2,
		[](const FxParams &p) { return p.fx_fisheye; },
		[](FxParams &p, float v) { p.fx_fisheye = v; },
		LQ("往右拉出 8mm 广角凸起大头鱼眼，往左拉出向内凹陷畸变", "Positive = 8mm wide convex fisheye; Negative = pincushion"));
	addFloatSlider(
		l5, LQ("📺 电视机黑边", "📺 CRT Curvature"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.fx_crt_curvature; },
		[](FxParams &p, float v) { p.fx_crt_curvature = v; },
		LQ("模拟老式大屁股电视机的曲面屏幕和圆角黑边", "Retro curved CRT tube bezel and corner rounding"));
	addFloatSlider(
		l5, LQ("▤ 电视扫描线", "▤ Scanlines"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.fx_scanlines; },
		[](FxParams &p, float v) { p.fx_scanlines = v; },
		LQ("加上复古显像管的细密横向条纹和荧光像素点", "Fine horizontal CRT scanlines and RGB phosphor triads"));
	addFloatSlider(
		l5, LQ("⚡ 故障花屏", "⚡ Digital Glitch"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.fx_glitch; },
		[](FxParams &p, float v) { p.fx_glitch = v; },
		LQ("随机横向错位撕裂和红青色分离，赛博朋克必备", "Random horizontal slice tearing and RGB split bursts"));
	addFloatSlider(
		l5, LQ("〰️ 信号波纹", "〰️ VHS Signal Wave"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.fx_signal_wave; },
		[](FxParams &p, float v) { p.fx_signal_wave = v; },
		LQ("模拟录像带信号不稳的水波抖动和滚动雪花条", "Analog VHS tape wobble and rolling static snow"));
	addFloatSlider(
		l5, LQ("💫 全息扫光", "💫 Hologram Sweep"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.fx_flicker; },
		[](FxParams &p, float v) { p.fx_flicker = v; },
		LQ("屏幕轻微闪烁并有一道科幻全息光带从上往下扫过", "Subtle flicker with a descending sci-fi hologram scan bar"));

	addFloatSlider(
		l5, LQ("🟩 马赛克块大小", "🟩 Mosaic Size"), 0.0f, 64.0f, 0,
		[](const FxParams &p) { return p.fx_mosaic; },
		[](FxParams &p, float v) { p.fx_mosaic = v; },
		LQ("正方形像素化马赛克（>0 即刻生效，无需额外开关；UI 弹幕豁免层始终保持清晰）",
		   "Square pixel mosaic (active immediately when >0; UI/HUD bypass layers stay razor-sharp)"),
		" px");

	auto *mos_row = new QHBoxLayout();
	mos_row->setSpacing(5);
	auto *mos_lbl = new QLabel(LQ("马赛克范围", "Mosaic Target"));
	mos_lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");
	mosaic_target_combo_ = new NoWheelComboBox();
	configure_responsive_combo(mosaic_target_combo_);
	mosaic_target_combo_->addItem(LQ("📺 全画面像素化", "📺 Full Scene"), 0);
	mosaic_target_combo_->addItem(LQ("👤 仅角色打码", "👤 Character Only"), 1);
	mosaic_target_combo_->addItem(LQ("🖼 仅背景像素化", "🖼 BG Only"), 2);
	mosaic_target_combo_->addItem(LQ("📑 仅指定图层", "📑 Selected Layers"), 3);
	auto *mos_pick_btn = new QPushButton(LQ("选图层", "Layers"));
	mos_pick_btn->setFixedHeight(28);
	mos_pick_btn->setCursor(Qt::PointingHandCursor);
	mos_pick_btn->setToolTip(LQ("打开「📑 图层」页勾选指定打码图层或设置单层马赛克",
				    "Open Layers tab to select mosaic layers or set per-layer mosaic"));
	mos_row->addWidget(mos_lbl);
	mos_row->addWidget(mosaic_target_combo_, 1);
	mos_row->addWidget(mos_pick_btn);
	l5->addLayout(mos_row);

	connect(mosaic_target_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		recordUndoPoint();
		working_params_.fx_mosaic_target = mosaic_target_combo_->itemData(idx).toInt();
		syncWidgetsFromParams(working_params_, mosaic_target_combo_);
		pushUiParamsToFilter(false, true);
	});
	connect(mos_pick_btn, &QPushButton::clicked, this, [this]() {
		if (nav_bar_ && pages_stack_) {
			nav_bar_->setCurrentIndex(3);
			pages_stack_->setCurrentIndex(3);
		}
	});
	lay->addWidget(sec5);

	// --- 手风琴 6：圆形聚光灯 ---
	auto *sec_spot = new CollapsibleCard(
		LQ("🔦 圆形聚光灯", "🔦 Followspot"), false,
		LQ("打出一圈复古剧场圆形追光，圈内主角温暖通透、圈外整片压黑，独唱歌回超绝。",
		   "Theatrical circular followspot: bright warm subject inside the beam, dramatic dark theater outside."));
	auto *ls = sec_spot->bodyLayout();
	addBoolToggle(
		ls, LQ("🔦 开启圆形聚光", "🔦 Enable Followspot"), [](const FxParams &p) { return p.spot_enabled; },
		[](FxParams &p, bool v) { p.spot_enabled = v; },
		LQ("打开后立刻在画面中打出一圈柔和的剧场圆形追光斑", "Casts a theatrical circular spotlight onto the scene"));
	addColorRow(
		ls, LQ("🎨 灯光颜色", "🎨 Spot Color"), [](const FxParams &p) { return p.spot_color; },
		[](FxParams &p, const Color3 &c) { p.spot_color = c; },
		LQ("追光灯的颜色（默认复古暖金，也可换冷月白或粉色）", "Followspot beam color (warm tungsten, moonlight, or pink)"));
	addFloatSlider(
		ls, LQ("🌑 周围压黑", "🌑 Outside Darkness"), 0.0f, 0.98f, 2,
		[](const FxParams &p) { return p.spot_outside_darkness; },
		[](FxParams &p, float v) { p.spot_outside_darkness = v; },
		LQ("把光圈外面的四周压黑，越高越有大剧院暗场沉浸感", "Darkens everything outside the spotlight beam"));
	addFloatSlider(
		ls, LQ("💡 光圈提亮", "💡 Beam Intensity"), 0.0f, 1.60f, 2,
		[](const FxParams &p) { return p.spot_intensity; },
		[](FxParams &p, float v) { p.spot_intensity = v; },
		LQ("让光圈里面的主角和幕布更通透发光（自带防炸脸保护）", "Illuminates subject & backdrop inside the beam with highlight guard"));
	addFloatSlider(
		ls, LQ("⭕ 光圈大小", "⭕ Beam Radius"), 0.10f, 0.95f, 2,
		[](const FxParams &p) { return p.spot_radius; },
		[](FxParams &p, float v) { p.spot_radius = v; },
		LQ("放大或缩小圆形聚光斑的照射范围", "Radius of the circular spotlight"));
	addFloatSlider(
		ls, LQ("🌫️ 边缘柔和", "🌫️ Edge Softness"), 0.04f, 0.85f, 2,
		[](const FxParams &p) { return p.spot_softness; },
		[](FxParams &p, float v) { p.spot_softness = v; },
		LQ("往左光圈边界更清晰利落，往右过渡更柔和自然", "Left = crisp theatrical lens cutoff; Right = soft falloff"));
	addFloatSlider(
		ls, LQ("↕️ 椭圆比例", "↕️ Aspect Ratio"), 0.50f, 1.60f, 2,
		[](const FxParams &p) { return p.spot_aspect; },
		[](FxParams &p, float v) { p.spot_aspect = v; },
		LQ("1.0 是正圆，调小变竖椭圆照全身，调大变横椭圆照桌面", "1.0 = circle; <1.0 tall oval for standing; >1.0 wide oval"));
	addFloatSlider(
		ls, LQ("↔️ 灯光左右", "↔️ Spot X"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.spot_x; },
		[](FxParams &p, float v) { p.spot_x = v; },
		LQ("左右移动圆光斑，对准你的位置", "Horizontal center of the followspot"));
	addFloatSlider(
		ls, LQ("↕️ 灯光上下", "↕️ Spot Y"), 0.0f, 1.0f, 2, [](const FxParams &p) { return p.spot_y; },
		[](FxParams &p, float v) { p.spot_y = v; },
		LQ("上下移动圆光斑，对准人物上半身或脸部", "Vertical center of the followspot"));
	addFloatSlider(
		ls, LQ("📐 空气光柱", "📐 Overhead Air Cone"), 0.0f, 1.20f, 2,
		[](const FxParams &p) { return p.spot_beam_haze; },
		[](FxParams &p, float v) { p.spot_beam_haze = v; },
		LQ("从顶上斜射下来的一缕淡淡空气光柱，拉到 0 只留圆灯斑", "Subtle diagonal volumetric haze cone from overhead (0 = spot only)"));
	lay->addWidget(sec_spot);

	// --- 手风琴 7：舞台灯光 ---
	auto *sec6 = new CollapsibleCard(
		LQ("🎤 舞台灯光", "🎤 Stage Rig"), false,
		LQ("歌回与 Live 演唱会灯阵：顶部双色摇头光束、主角追光和底部干冰雾光，自动避让不遮脸。",
		   "Live concert rig: dual-color sweeping overhead beams, center spot & dry-ice floor glow with face protection."));
	auto *l6 = sec6->bodyLayout();
	addBoolToggle(
		l6, LQ("🎤 开启舞台灯阵", "🎤 Enable Stage Rig"), [](const FxParams &p) { return p.stage_enabled; },
		[](FxParams &p, bool v) { p.stage_enabled = v; },
		LQ("总开关：一键打开演唱会摇头灯柱与舞台脚灯", "Master switch for concert beams & floor glow"));
	addColorRow(
		l6, LQ("🎨 主灯颜色 A", "🎨 Beam Color A"), [](const FxParams &p) { return p.stage_color_a; },
		[](FxParams &p, const Color3 &c) { p.stage_color_a = c; },
		LQ("单数光束和左侧地灯的颜色", "Color of odd beams and left stage floor glow"));
	addColorRow(
		l6, LQ("🎨 副灯颜色 B", "🎨 Beam Color B"), [](const FxParams &p) { return p.stage_color_b; },
		[](FxParams &p, const Color3 &c) { p.stage_color_b = c; },
		LQ("双数光束和右侧地灯的撞色", "Accent color of even beams and right floor glow"));
	addFloatSlider(
		l6, LQ("🔦 摇头光柱", "🔦 Moving Beams"), 0.0f, 1.8f, 2,
		[](const FxParams &p) { return p.stage_beam_strength; },
		[](FxParams &p, float v) { p.stage_beam_strength = v; },
		LQ("从画面顶上往下扫射的舞台光柱亮度", "Brightness of sweeping overhead stage beams"));
	addFloatSlider(
		l6, LQ("🔢 光柱数量", "🔢 Beam Count"), 2.0f, 8.0f, 0,
		[](const FxParams &p) { return p.stage_beam_count; },
		[](FxParams &p, float v) { p.stage_beam_count = v; },
		LQ("顶上同时亮几盏摇头灯（2 到 8 盏）", "Number of overhead stage lights (2–8)"), LQ(" 盏", ""));
	addFloatSlider(
		l6, LQ("📐 光柱宽窄", "📐 Beam Width"), 0.15f, 1.0f, 2,
		[](const FxParams &p) { return p.stage_beam_width; },
		[](FxParams &p, float v) { p.stage_beam_width = v; },
		LQ("调小像细锐激光束，调大像宽大舞台面光", "Narrow for laser beams, wide for stage wash"));
	addFloatSlider(
		l6, LQ("🔄 摇摆速度", "🔄 Sweep Speed"), 0.0f, 2.0f, 2,
		[](const FxParams &p) { return p.stage_sweep_speed; },
		[](FxParams &p, float v) { p.stage_sweep_speed = v; },
		LQ("拉到 0 保持静止定光，拉大就会像现场一样左右扫射", "0 = static beams; higher = sweeping live motion"));
	addFloatSlider(
		l6, LQ("🎯 中央追光", "🎯 Center Spot"), 0.0f, 1.5f, 2,
		[](const FxParams &p) { return p.stage_spotlight; },
		[](FxParams &p, float v) { p.stage_spotlight = v; },
		LQ("从正上方照在主角身上的柔和空气追光柱", "Soft top-down air spotlight centered on the performer"));
	addFloatSlider(
		l6, LQ("💨 底部干冰光", "💨 Floor Fog Glow"), 0.0f, 1.5f, 2,
		[](const FxParams &p) { return p.stage_floor_glow; },
		[](FxParams &p, float v) { p.stage_floor_glow = v; },
		LQ("画面最底向上泛起的双色舞台烟雾脚灯", "Dual-color dry-ice stage uplighting along the bottom edge"));
	addFloatSlider(
		l6, LQ("🎵 节奏呼吸", "🎵 Beat Pulse"), 0.0f, 1.0f, 2,
		[](const FxParams &p) { return p.stage_pulse; },
		[](FxParams &p, float v) { p.stage_pulse = v; },
		LQ("让双色灯光跟着节奏交替明暗闪烁，拉到 0 保持稳定", "Alternating rhythmic dimming pulse (0 = steady)"));
	lay->addWidget(sec6);

	lay->addStretch(1);
	return make_responsive_scroll(content);
}

// =============================================================================
// Tab 3: 图层设置（独立光圈模糊 + 角色/免特效/免模糊 + 画质与呼吸视差）
// =============================================================================
QWidget *OpticsDock::buildLayersAndSettingsTab()
{
	auto *page = new QWidget();
	auto *lay = new QVBoxLayout(page);
	lay->setContentsMargins(0, 2, 2, 10);
	lay->setSpacing(8);

	// --- 多场景专属预设联动卡片 ---
	auto *scene_card = new StudioCard(
		LQ("🎬 多场景专属预设", "🎬 Per-Scene Presets"),
		LQ("给不同 OBS 场景分别指定不同的默认预设：无论是每个场景独立挂滤镜，还是嵌套共用同一个滤镜，在 OBS 切场景都会自动丝滑切换到对应预设。",
		   "Assign a different preset to each OBS scene. Works seamlessly whether scenes have dedicated filters or share a nested filter — switching scenes in OBS morphs automatically."));
	auto *slay = scene_card->bodyLayout();

	scene_bindings_host_ = new QWidget();
	scene_bindings_host_->setStyleSheet("background: transparent;");
	scene_bindings_layout_ = new QVBoxLayout(scene_bindings_host_);
	scene_bindings_layout_->setContentsMargins(0, 0, 0, 0);
	scene_bindings_layout_->setSpacing(5);
	slay->addWidget(scene_bindings_host_);

	auto *sc_refresh_btn = new QPushButton(LQ("↻ 刷新场景列表", "↻ Refresh Scenes"));
	sc_refresh_btn->setFixedHeight(26);
	sc_refresh_btn->setCursor(Qt::PointingHandCursor);
	connect(sc_refresh_btn, &QPushButton::clicked, this, &OpticsDock::refreshSceneBindings);
	slay->addWidget(sc_refresh_btn);
	lay->addWidget(scene_card);

	auto *layer_card = new StudioCard(
		LQ("📑 图层管理", "📑 Scene Layers"),
		LQ("每层都能单独调光圈模糊、明暗曝光和像素马赛克（双击滑条归零）；点「角色」标皮套、「免特效」跳过滤镜调色、「免模糊」保持清晰、「马赛克」一键指定打码图层。",
		   "Set per-layer blur, brightness & mosaic (double-click any slider to reset). Tags: Char = subject, No FX = bypass grading, Sharp = bypass blur, Mosaic = target layer for mosaic."));
	auto *llay = layer_card->bodyLayout();

	layer_cards_host_ = new QWidget();
	layer_cards_host_->setStyleSheet("background: transparent;");
	layer_cards_layout_ = new QVBoxLayout(layer_cards_host_);
	layer_cards_layout_->setContentsMargins(0, 0, 0, 0);
	layer_cards_layout_->setSpacing(6);
	llay->addWidget(layer_cards_host_);

	auto *btn_grid = new QGridLayout();
	btn_grid->setContentsMargins(0, 0, 0, 0);
	btn_grid->setHorizontalSpacing(5);
	btn_grid->setVerticalSpacing(5);

	auto *refresh_layers_btn = new QPushButton(LQ("↻ 重扫图层", "↻ Rescan"));
	refresh_layers_btn->setFixedHeight(26);
	refresh_layers_btn->setMinimumWidth(0);
	refresh_layers_btn->setCursor(Qt::PointingHandCursor);
	refresh_layers_btn->setToolTip(LQ("重新扫描当前 OBS 场景的所有图层", "Rescan all layers in the active OBS scene"));

	auto *clear_blur_btn = new QPushButton(LQ("🧹 清单层模糊", "🧹 Clear Blur"));
	clear_blur_btn->setFixedHeight(26);
	clear_blur_btn->setMinimumWidth(0);
	clear_blur_btn->setCursor(Qt::PointingHandCursor);
	clear_blur_btn->setToolTip(LQ("一键把所有图层的单独模糊清零", "Reset all per-layer blur overrides to 0"));

	auto *clear_bright_btn = new QPushButton(LQ("☀ 清单层明暗", "☀ Reset Light"));
	clear_bright_btn->setFixedHeight(26);
	clear_bright_btn->setMinimumWidth(0);
	clear_bright_btn->setCursor(Qt::PointingHandCursor);
	clear_bright_btn->setToolTip(LQ("一键把所有图层的单独明暗恢复为 0.00 EV",
					"Reset all per-layer brightness overrides to 0.00 EV"));

	auto *clear_mosaic_btn = new QPushButton(LQ("🟩 清单层马赛克", "🟩 Clear Mosaic"));
	clear_mosaic_btn->setFixedHeight(26);
	clear_mosaic_btn->setMinimumWidth(0);
	clear_mosaic_btn->setCursor(Qt::PointingHandCursor);
	clear_mosaic_btn->setToolTip(LQ("一键取消所有图层的「马赛克」勾选并将所有单层打码清零",
					"Uncheck all Mosaic layer tags and reset all per-layer mosaic sizes to 0 px"));

	btn_grid->addWidget(refresh_layers_btn, 0, 0);
	btn_grid->addWidget(clear_blur_btn, 0, 1);
	btn_grid->addWidget(clear_bright_btn, 1, 0);
	btn_grid->addWidget(clear_mosaic_btn, 1, 1);
	btn_grid->setColumnStretch(0, 1);
	btn_grid->setColumnStretch(1, 1);
	llay->addLayout(btn_grid);

	connect(refresh_layers_btn, &QPushButton::clicked, this, &OpticsDock::refreshSceneItems);
	connect(clear_blur_btn, &QPushButton::clicked, this, &OpticsDock::onClearAllLayerBlurs);
	connect(clear_bright_btn, &QPushButton::clicked, this, &OpticsDock::onClearAllLayerExposures);
	connect(clear_mosaic_btn, &QPushButton::clicked, this, &OpticsDock::onClearAllLayerMosaics);
	lay->addWidget(layer_card);

	auto *perf_card = new StudioCard(
		LQ("⚙️ 画质与呼吸", "⚙️ Quality & Parallax"),
		LQ("选显卡性能档位，或打开「呼吸视差」让背景、人物、前景轻轻错位浮动，静态背景秒变活！",
		   "Choose GPU performance tier or enable 2.5D Breathing Parallax so BG, character, and FG gently drift in depth."));
	auto *play = perf_card->bodyLayout();

	auto *q_lbl = new QLabel(LQ("⚙️ 渲染画质", "⚙️ Render Quality"));
	q_lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px;");
	play->addWidget(q_lbl);
	quality_combo_ = new NoWheelComboBox();
	configure_responsive_combo(quality_combo_);
	quality_combo_->addItem(LQ("轻量档 · 更省显卡", "Lite · Lowest GPU"), 0);
	quality_combo_->addItem(LQ("标准档 · 推荐日常直播", "Standard · Recommended"), 1);
	quality_combo_->addItem(LQ("剧场档 · 极致光圈模糊", "Cinema · Ultra Aperture Blur"), 2);
	play->addWidget(quality_combo_);

	connect(quality_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
		if (syncing_ui_ || idx < 0)
			return;
		working_params_.quality_tier = quality_combo_->itemData(idx).toInt();
		pushUiParamsToFilter(false, true);
	});

	addFloatSlider(
		play, LQ("⏱️ 切预设渐变", "⏱️ Preset Morph"), 0.0f, 3.5f, 2,
		[](const FxParams &p) { return p.morph_duration; },
		[](FxParams &p, float v) { p.morph_duration = v; },
		LQ("点不同预设卡片或切场景时画面丝滑过渡的秒数", "Smooth crossfade duration when switching presets or scenes"),
		LQ(" 秒", " s"));
	addBoolToggle(
		play, LQ("🫁 镜头呼吸视差", "🫁 Breathing Parallax"),
		[](const FxParams &p) { return p.parallax_enabled; },
		[](FxParams &p, bool v) { p.parallax_enabled = v; },
		LQ("打开后背景、人物和前景会像手持相机呼吸一样错位轻晃，立体感超强",
		   "Adds gentle opposing 2.5D depth drift between BG, character, and FG"));
	addFloatSlider(
		play, LQ("🌊 呼吸幅度", "🌊 Parallax Strength"), 0.0f, 1.50f, 2,
		[](const FxParams &p) { return p.parallax_amount; },
		[](FxParams &p, float v) { p.parallax_amount = v; },
		LQ("控制背景和前景错位晃动的大小，推荐 0.40~0.80", "Amount of 2.5D depth sway (recommended 0.40–0.80)"));
	addFloatSlider(
		play, LQ("⏱️ 呼吸速度", "⏱️ Parallax Speed"), 0.10f, 2.00f, 2,
		[](const FxParams &p) { return p.parallax_speed; },
		[](FxParams &p, float v) { p.parallax_speed = v; },
		LQ("控制呼吸晃动的快慢，调慢舒缓治愈，调快更有动感", "Speed of camera breathing motion"));
	lay->addWidget(perf_card);

	lay->addStretch(1);
	return make_responsive_scroll(page);
}

// =============================================================================
// Responsive Control Builders (Short icon titles + click "?" to expand 1-line plain-Chinese hint!)
// =============================================================================

void OpticsDock::addFloatSlider(QVBoxLayout *layout, const QString &label, float min_v, float max_v, int decimals,
				std::function<float(const FxParams &)> getter,
				std::function<void(FxParams &, float)> setter, const QString &tooltip,
				const QString &suffix)
{
	auto *box = new QVBoxLayout();
	box->setContentsMargins(0, 1, 0, 2);
	box->setSpacing(3);

	auto *top = new QHBoxLayout();
	top->setContentsMargins(0, 0, 0, 0);
	top->setSpacing(4);

	auto *lbl = new QLabel(label);
	lbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
	lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");

	QLabel *hint_lbl = nullptr;
	InfoCircleButton *help_btn = nullptr;
	if (!tooltip.isEmpty()) {
		hint_lbl = new QLabel(tooltip);
		hint_lbl->setObjectName("ovfxItemHint");
		hint_lbl->setWordWrap(true);
		hint_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		hint_lbl->setVisible(false);

		help_btn = new InfoCircleButton(14);
		help_btn->setToolTip(LQ("点一下展开/收起小白说明", "Click to expand/collapse tip"));
		connect(help_btn, &QAbstractButton::toggled, hint_lbl, &QLabel::setVisible);
	}

	auto *spin = new NoWheelDoubleSpinBox();
	spin->setRange(static_cast<double>(min_v), static_cast<double>(max_v));
	spin->setDecimals(decimals);
	double step = (decimals == 0) ? 1.0 : (decimals == 1 ? 0.5 : (decimals == 2 ? 0.05 : 0.005));
	spin->setSingleStep(step);
	if (!suffix.isEmpty())
		spin->setSuffix(suffix);

	top->addWidget(lbl);
	if (help_btn)
		top->addWidget(help_btn, 0, Qt::AlignVCenter);
	top->addStretch(1);
	top->addWidget(spin);

	auto *slider = new NoWheelSlider(Qt::Horizontal);
	slider->setRange(0, 1000);
	slider->setMinimumWidth(0);
	slider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	const QString dbl_tip = LQ("双击滑动条恢复默认值", "Double-click slider to reset to default");
	if (!tooltip.isEmpty()) {
		lbl->setToolTip(tooltip);
		slider->setToolTip(tooltip + "\n（" + dbl_tip + "）");
		spin->setToolTip(tooltip + LQ("\n（点这里可直接输数字，按回车生效）", "\n(Click to type exact number & press Enter)"));
	} else {
		slider->setToolTip(dbl_tip);
	}

	box->addLayout(top);
	if (hint_lbl)
		box->addWidget(hint_lbl);
	box->addWidget(slider);
	layout->addLayout(box);

	FloatRow fr{slider, spin, min_v, max_v, decimals, suffix, std::move(getter), std::move(setter)};
	size_t idx = float_rows_.size();
	float_rows_.push_back(std::move(fr));

	slider->setResetCallback([this, idx]() { resetFloatSliderToDefault(idx); });

	connect(slider, &QSlider::valueChanged, this, [this, idx](int raw) {
		const auto &r = float_rows_[idx];
		float norm = static_cast<float>(raw) / 1000.0f;
		float v = r.min_v + (r.max_v - r.min_v) * norm;
		if (syncing_ui_)
			return;
		beginContinuousUndo();
		r.setter(working_params_, v);
		syncWidgetsFromParams(working_params_, r.slider);
		pushUiParamsToFilter(false, false);
		scheduleDebouncedPersist();
	});

	connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, idx](double dv) {
		if (syncing_ui_)
			return;
		recordUndoPoint();
		const auto &r = float_rows_[idx];
		float v = std::clamp(static_cast<float>(dv), r.min_v, r.max_v);
		r.setter(working_params_, v);
		syncWidgetsFromParams(working_params_, r.spin);
		pushUiParamsToFilter(false, true);
	});
}

void OpticsDock::addBoolToggle(QVBoxLayout *layout, const QString &label, std::function<bool(const FxParams &)> getter,
			       std::function<void(FxParams &, bool)> setter, const QString &tooltip)
{
	auto *box = new QVBoxLayout();
	box->setContentsMargins(0, 2, 0, 2);
	box->setSpacing(3);

	auto *row = new QHBoxLayout();
	row->setContentsMargins(0, 0, 0, 0);
	row->setSpacing(4);

	auto *lbl = new QLabel(label);
	lbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
	lbl->setStyleSheet("color: #E2E8F0; font-size: 11.5px; background: transparent;");

	QLabel *hint_lbl = nullptr;
	InfoCircleButton *help_btn = nullptr;
	if (!tooltip.isEmpty()) {
		hint_lbl = new QLabel(tooltip);
		hint_lbl->setObjectName("ovfxItemHint");
		hint_lbl->setWordWrap(true);
		hint_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		hint_lbl->setVisible(false);

		help_btn = new InfoCircleButton(14);
		help_btn->setToolTip(LQ("点一下展开/收起小白说明", "Click to expand/collapse tip"));
		connect(help_btn, &QAbstractButton::toggled, hint_lbl, &QLabel::setVisible);
	}

	auto *sw = new PillToggleSwitch();
	if (!tooltip.isEmpty()) {
		lbl->setToolTip(tooltip);
		sw->setToolTip(tooltip);
	}

	row->addWidget(lbl);
	if (help_btn)
		row->addWidget(help_btn, 0, Qt::AlignVCenter);
	row->addStretch(1);
	row->addWidget(sw);
	box->addLayout(row);
	if (hint_lbl)
		box->addWidget(hint_lbl);
	layout->addLayout(box);

	size_t idx = bool_rows_.size();
	bool_rows_.push_back({sw, std::move(getter), std::move(setter)});

	connect(sw, &PillToggleSwitch::toggled, this, [this, idx](bool checked) {
		if (syncing_ui_)
			return;
		recordUndoPoint();
		bool_rows_[idx].setter(working_params_, checked);
		syncWidgetsFromParams(working_params_, bool_rows_[idx].toggle);
		pushUiParamsToFilter(false, true);
	});
}

void OpticsDock::addColorRow(QVBoxLayout *layout, const QString &label, std::function<Color3(const FxParams &)> getter,
			     std::function<void(FxParams &, const Color3 &)> setter, const QString &tooltip)
{
	auto *box = new QVBoxLayout();
	box->setContentsMargins(0, 1, 0, 2);
	box->setSpacing(3);

	auto *row = new QHBoxLayout();
	row->setContentsMargins(0, 0, 0, 0);
	row->setSpacing(4);

	auto *lbl = new QLabel(label);
	lbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
	lbl->setStyleSheet("color: #CBD5E1; font-size: 11.5px; background: transparent;");
	if (!tooltip.isEmpty())
		lbl->setToolTip(tooltip);

	QLabel *hint_lbl = nullptr;
	InfoCircleButton *help_btn = nullptr;
	if (!tooltip.isEmpty()) {
		hint_lbl = new QLabel(tooltip);
		hint_lbl->setObjectName("ovfxItemHint");
		hint_lbl->setWordWrap(true);
		hint_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		hint_lbl->setVisible(false);

		help_btn = new InfoCircleButton(14);
		help_btn->setToolTip(LQ("点一下展开/收起小白说明", "Click to expand/collapse tip"));
		connect(help_btn, &QAbstractButton::toggled, hint_lbl, &QLabel::setVisible);
	}

	auto *ctrl = new ColorControlWidget(LQ("选择", "Pick ") + label);
	if (!tooltip.isEmpty())
		ctrl->setToolTip(tooltip);

	row->addWidget(lbl);
	if (help_btn)
		row->addWidget(help_btn, 0, Qt::AlignVCenter);
	row->addStretch(1);
	row->addWidget(ctrl);
	box->addLayout(row);
	if (hint_lbl)
		box->addWidget(hint_lbl);
	layout->addLayout(box);

	size_t idx = color_rows_.size();
	color_rows_.push_back({ctrl, std::move(getter), std::move(setter)});

	// Live preview while moving screen eyedropper over OBS preview (no disk spam)
	connect(ctrl, &ColorControlWidget::colorPreviewed, this, [this, idx](const Color3 &c) {
		if (syncing_ui_)
			return;
		beginContinuousUndo();
		color_rows_[idx].setter(working_params_, c);
		syncWidgetsFromParams(working_params_, color_rows_[idx].ctrl);
		pushUiParamsToFilter(false, false);
	});

	// Final commit on click or QColorDialog accept
	connect(ctrl, &ColorControlWidget::colorChanged, this, [this, idx](const Color3 &c) {
		if (syncing_ui_)
			return;
		if (pending_undo_)
			flushPendingUndo();
		else
			recordUndoPoint();
		color_rows_[idx].setter(working_params_, c);
		syncWidgetsFromParams(working_params_, color_rows_[idx].ctrl);
		pushUiParamsToFilter(false, true);
	});
}

// =============================================================================
// Preset Cards & Responsive Grid Reflow
// =============================================================================

void OpticsDock::rebuildPresetCardGrid(int columns)
{
	if (!preset_grid_)
		return;
	const int cols = std::max(1, columns);
	while (QLayoutItem *it = preset_grid_->takeAt(0)) {
		if (QWidget *w = it->widget()) {
			// Delete temporary empty-state placeholders, keep live PresetCardButtons
			if (std::find(preset_cards_.begin(), preset_cards_.end(), w) == preset_cards_.end()) {
				w->deleteLater();
			}
		}
		delete it;
	}
	if (preset_cards_.empty()) {
		auto *empty = new QLabel(
			LQ("当前未安装预设包\n可直接点击上方「智能一键打光」自动出片，或点下方「导入预设包」加载 .ovfxpreset / .ovfxpack",
			   "No preset packs installed yet.\nClick 'Smart Auto-Match' above for 1-click lighting, or 'Import Pack' to load .ovfxpreset / .ovfxpack files."),
			preset_grid_host_);
		empty->setWordWrap(true);
		empty->setAlignment(Qt::AlignCenter);
		empty->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		empty->setStyleSheet(
			"QLabel { background: #131722; color: #7C879E; font-size: 11px; "
			"border: 1px dashed #2A3248; border-radius: 8px; padding: 14px 10px; }");
		preset_grid_->addWidget(empty, 0, 0, 1, 2);
		preset_grid_->setColumnStretch(0, 1);
		preset_grid_->setColumnStretch(1, 0);
		return;
	}
	for (int i = 0; i < static_cast<int>(preset_cards_.size()); ++i) {
		preset_grid_->addWidget(preset_cards_[i], i / cols, i % cols);
	}
	for (int c = 0; c < 2; ++c) {
		preset_grid_->setColumnStretch(c, c < cols ? 1 : 0);
	}
}

void OpticsDock::rebuildPresetActionBar(bool compact)
{
	if (!preset_actions_grid_ || !import_btn_ || !studio_btn_)
		return;
	while (QLayoutItem *it = preset_actions_grid_->takeAt(0)) {
		delete it;
	}
	import_btn_->setText(compact ? LQ("导入预设", "Import") : LQ("导入预设包", "Import Pack"));
	studio_btn_->setText(compact ? LQ("做多图层", "Studio") : LQ("制作多图层场景", "Scene Studio"));

	// Balanced 6-column grid: Row 0 = 2 primary CTAs (3+3), Row 1 = 3 utility tools (2+2+2)
	preset_actions_grid_->addWidget(import_btn_, 0, 0, 1, 3);
	preset_actions_grid_->addWidget(studio_btn_, 0, 3, 1, 3);
	preset_actions_grid_->addWidget(save_btn_, 1, 0, 1, 2);
	preset_actions_grid_->addWidget(export_btn_, 1, 2, 1, 2);
	preset_actions_grid_->addWidget(folder_btn_, 1, 4, 1, 2);
	for (int c = 0; c < 6; ++c) {
		preset_actions_grid_->setColumnStretch(c, 1);
	}
}

void OpticsDock::updatePresetCardSelection()
{
	QString active_id = QString::fromStdString(working_params_.active_preset_id);
	for (PresetCardButton *card : preset_cards_) {
		card->setSelected(card->presetId() == active_id);
	}
}

void OpticsDock::onPresetCardClicked(const QString &preset_id)
{
	if (!active_handle_)
		return;
	const PresetEntry *entry = PresetManager::instance().find_by_id(preset_id.toStdString());
	if (!entry)
		return;

	const bool auto_assets = auto_load_assets_toggle_ && auto_load_assets_toggle_->isChecked();
	applyPresetToHandle(active_handle_, *entry, true, auto_assets, true, true);

	// If the active OBS scene already had a bound preset rule, keep that binding in sync with the user's new pick
	const std::string col = get_current_obs_collection_name();
	const std::string cur_scene = get_current_obs_scene_name();
	if (!cur_scene.empty() && !PresetManager::instance().get_scene_preset(col, cur_scene).empty()) {
		PresetManager::instance().set_scene_preset(col, cur_scene, entry->id);
		refreshSceneBindings();
	}
	updateSceneContextUi();
}

void OpticsDock::applyPresetToHandle(void *handle, const PresetEntry &entry, bool is_active_ui, bool allow_assets,
				     bool record_undo, bool morph)
{
	if (!handle)
		return;

	FxParams base_p{};
	if (is_active_ui && handle == active_handle_) {
		base_p = working_params_;
	} else if (!AnimeFilter::get_instance_params(handle, base_p)) {
		return;
	}

	if (is_active_ui) {
		++asset_req_gen_;
		asset_downloader_.cancel();
		if (dl_progress_box_)
			dl_progress_box_->setVisible(false);
		if (preset_desc_label_) {
			preset_desc_label_->setText(
				LQ("已选用【%1】%2", "Applied [%1] %2")
					.arg(QString::fromStdString(entry.pack_name),
					     QString::fromStdString(entry.description)));
			preset_desc_label_->setVisible(true);
		}
		if (record_undo)
			recordUndoPoint();
	}

	FxParams next = entry.params;
	next.character_sources = base_p.character_sources;
	if (allow_assets) {
		auto clean_uis = strip_managed_names(split_source_list(base_p.ui_bypass_sources));
		auto clean_blurbyp = strip_managed_names(split_source_list(base_p.blur_bypass_sources));
		auto clean_mosaics = strip_managed_names(split_source_list(base_p.mosaic_sources));
		auto clean_blurs = strip_managed_blurs(parse_layer_blur_map(base_p.layer_blur_overrides));
		auto clean_exps = strip_managed_blurs(parse_layer_exposure_map(base_p.layer_exposure_overrides));
		auto clean_lmosaics = strip_managed_blurs(parse_layer_mosaic_map(base_p.layer_mosaic_overrides));
		next.ui_bypass_sources = join_source_list(clean_uis);
		next.blur_bypass_sources = join_source_list(clean_blurbyp);
		next.mosaic_sources = join_source_list(clean_mosaics);
		next.layer_blur_overrides = serialize_layer_blur_map(clean_blurs);
		next.layer_exposure_overrides = serialize_layer_exposure_map(clean_exps);
		next.layer_mosaic_overrides = serialize_layer_mosaic_map(clean_lmosaics);
	} else {
		next.ui_bypass_sources = base_p.ui_bypass_sources;
		next.blur_bypass_sources = base_p.blur_bypass_sources;
		next.mosaic_sources = base_p.mosaic_sources;
		next.layer_blur_overrides = base_p.layer_blur_overrides;
		next.layer_exposure_overrides = base_p.layer_exposure_overrides;
		next.layer_mosaic_overrides = base_p.layer_mosaic_overrides;
	}
	next.quality_tier = base_p.quality_tier;
	next.ab_compare_enabled = base_p.ab_compare_enabled;
	next.ab_split_pos = base_p.ab_split_pos;
	next.morph_duration = base_p.morph_duration;
	next.active_preset_id = entry.id;

	// Preserve user's 2.5D cinema camera framing & transition settings across lighting preset switches
	next.cam_enabled = base_p.cam_enabled;
	next.cam_pan_x = base_p.cam_pan_x;
	next.cam_pan_y = base_p.cam_pan_y;
	next.cam_zoom = base_p.cam_zoom;
	next.cam_roll_deg = base_p.cam_roll_deg;
	next.cam_parallax = base_p.cam_parallax;
	next.cam_dof_rack = base_p.cam_dof_rack;
	next.cam_handheld = base_p.cam_handheld;
	next.cam_motion_mode = base_p.cam_motion_mode;
	next.cam_motion_speed = base_p.cam_motion_speed;
	next.cam_motion_amp = base_p.cam_motion_amp;
	next.cam_transition_style = base_p.cam_transition_style;
	next.cam_transition_dur = base_p.cam_transition_dur;
	next.cam_sync_preset_transition = base_p.cam_sync_preset_transition;
	next.active_camera_shot_id = base_p.active_camera_shot_id;
	next.cam_beat_enabled = base_p.cam_beat_enabled;
	next.cam_beat_audio_source = base_p.cam_beat_audio_source;
	next.cam_beat_group_size = base_p.cam_beat_group_size;
	next.cam_beat_switch_groups = base_p.cam_beat_switch_groups;
	next.cam_beat_sensitivity = base_p.cam_beat_sensitivity;
	next.cam_beat_order = base_p.cam_beat_order;

	if (is_active_ui && handle == active_handle_) {
		neutral_baseline_ = false;
		working_params_ = next;
		syncWidgetsFromParams(working_params_);
		pushUiParamsToFilter(morph, true);
	} else {
		AnimeFilter::apply_params_to_instance(handle, next, morph, true);
	}

	if (morph && next.cam_enabled && next.cam_sync_preset_transition) {
		const float pulse_dur = std::max(next.morph_duration, next.cam_transition_dur * 0.85f);
		AnimeFilter::trigger_preset_transition_pulse(handle, pulse_dur);
	}

	if (allow_assets) {
		if (!entry.asset_layers.empty()) {
			startLoadPresetAssets(handle, entry, is_active_ui);
		} else {
			if (morph && next.morph_duration > 0.05f) {
				AnimeFilter::snapshot_layers_for_crossfade(handle, next.morph_duration);
			}
			int removed = SceneAssetLoader::clear_managed_layers(handle);
			if (removed > 0 && is_active_ui && handle == active_handle_)
				refreshSceneItems();
		}
	}
}

void OpticsDock::startLoadPresetAssets(void *target_handle, const PresetEntry &entry, bool is_active_ui)
{
	if (!target_handle || entry.asset_layers.empty())
		return;

	const uint64_t my_gen = ++asset_req_gen_;
	const QString preset_title = QString::fromStdString(entry.name);
	const int total_layers = static_cast<int>(entry.asset_layers.size());

	if (is_active_ui && dl_progress_box_) {
		dl_progress_box_->setVisible(true);
		dl_progress_bar_->setValue(0);
		dl_status_label_->setText(
			LQ("正在准备【%1】的 %2 个场景图层...", "Preparing %2 scene layers for [%1]...")
				.arg(preset_title)
				.arg(total_layers));
	}

	asset_downloader_.fetch_layers_async(
		entry.id, entry.asset_layers,
		[my_gen, is_active_ui](int layer_idx, int total, const std::string &layer_name, int pct) {
			if (!g_dock_instance || !is_active_ui)
				return;
			QString qn = QString::fromStdString(layer_name);
			int overall = (total > 0) ? (((layer_idx - 1) * 100 + std::clamp(pct, 0, 100)) / total) : 0;
			QMetaObject::invokeMethod(
				g_dock_instance,
				[my_gen, layer_idx, total, qn, overall]() {
					if (!g_dock_instance || g_dock_instance->asset_req_gen_ != my_gen)
						return;
					if (g_dock_instance->dl_status_label_) {
						g_dock_instance->dl_status_label_->setText(
							LQ("拉取云端图层 (%1/%2)：%3", "Fetching layer (%1/%2): %3")
								.arg(layer_idx)
								.arg(total)
								.arg(qn));
					}
					if (g_dock_instance->dl_progress_bar_)
						g_dock_instance->dl_progress_bar_->setValue(overall);
				},
				Qt::QueuedConnection);
		},
		[my_gen, target_handle, preset_title, is_active_ui](const AssetBatchResult &res) {
			if (!g_dock_instance)
				return;
			QMetaObject::invokeMethod(
				g_dock_instance,
				[my_gen, target_handle, preset_title, is_active_ui, res]() {
					if (!g_dock_instance || g_dock_instance->asset_req_gen_ != my_gen)
						return;
					if (g_dock_instance->dl_progress_box_)
						g_dock_instance->dl_progress_box_->setVisible(false);
					if (res.cancelled)
						return;
					if (!res.ok) {
						if (is_active_ui && g_dock_instance->preset_desc_label_) {
							g_dock_instance->preset_desc_label_->setText(
								LQ("⚠ 云端图层载入失败：", "⚠ Cloud layer load failed: ") +
								QString::fromStdString(res.error_message));
							g_dock_instance->preset_desc_label_->setVisible(true);
						}
						return;
					}

					FxParams target_p{};
					if (!AnimeFilter::get_instance_params(target_handle, target_p))
						return;

					// Snapshot previous BG & FG textures RIGHT BEFORE swapping OBS sources so they
					// smoothly dissolve in linear light while the live VTuber stays 100% ghost-free!
					if (target_p.morph_duration > 0.05f) {
						AnimeFilter::snapshot_layers_for_crossfade(target_handle,
											   target_p.morph_duration);
					}

					auto chars = split_source_list(target_p.character_sources);
					auto user_uis = strip_managed_names(split_source_list(target_p.ui_bypass_sources));

					SceneAssetApplyReport rep = SceneAssetLoader::apply_resolved_layers(
						target_handle, res.layers, chars, user_uis);
					if (!rep.ok) {
						if (is_active_ui && g_dock_instance->preset_desc_label_) {
							g_dock_instance->preset_desc_label_->setText(
								LQ("⚠ 图层写入场景失败：", "⚠ Failed to insert layers: ") +
								QString::fromStdString(rep.error_message));
							g_dock_instance->preset_desc_label_->setVisible(true);
						}
						return;
					}

					// Merge preset-defined per-layer blurs, exposures & UI bypasses cleanly without clobbering user items
					auto merged_blurs =
						strip_managed_blurs(parse_layer_blur_map(target_p.layer_blur_overrides));
					for (const auto &kv : rep.applied_blurs) {
						merged_blurs[kv.first] = kv.second;
					}
					const std::string new_blurs = serialize_layer_blur_map(merged_blurs);

					auto merged_exps = strip_managed_blurs(
						parse_layer_exposure_map(target_p.layer_exposure_overrides));
					for (const auto &kv : rep.applied_exposures) {
						merged_exps[kv.first] = kv.second;
					}
					const std::string new_exps = serialize_layer_exposure_map(merged_exps);

					auto user_blurbyp =
						strip_managed_names(split_source_list(target_p.blur_bypass_sources));
					for (const auto &u : rep.applied_ui_names) {
						user_uis.push_back(u);
						user_blurbyp.push_back(u);
					}
					const std::string new_uis = join_source_list(user_uis);
					const std::string new_blurbyp = join_source_list(user_blurbyp);

					// Update target layer rules WITHOUT aborting the ongoing smooth morph!
					AnimeFilter::update_morph_target_layers(target_handle, new_uis, new_blurbyp,
										new_blurs, new_exps, true);

					if (g_dock_instance->active_handle_ == target_handle) {
						g_dock_instance->working_params_.ui_bypass_sources = new_uis;
						g_dock_instance->working_params_.blur_bypass_sources = new_blurbyp;
						g_dock_instance->working_params_.layer_blur_overrides = new_blurs;
						g_dock_instance->working_params_.layer_exposure_overrides = new_exps;
						g_dock_instance->refreshSceneItems();
					}

					if (is_active_ui && g_dock_instance->preset_desc_label_) {
						QString ui_part = rep.created_ui > 0
									  ? LQ(" · UI置顶 %1层", " · UI %1").arg(rep.created_ui)
									  : QString();
						g_dock_instance->preset_desc_label_->setText(
							LQ("☁ 已丝滑载入【%1】：背景 %2层 · 前景 %3层%4（已缓存本地，下次秒开）",
							   "☁ Smoothly loaded [%1]: %2 BG · %3 FG%4 (cached locally for instant switching)")
								.arg(preset_title)
								.arg(rep.created_bg)
								.arg(rep.created_fg)
								.arg(ui_part));
						g_dock_instance->preset_desc_label_->setVisible(true);
					}
				},
				Qt::QueuedConnection);
		});
}

void OpticsDock::onClearManagedLayersClicked()
{
	++asset_req_gen_;
	asset_downloader_.cancel();
	if (dl_progress_box_)
		dl_progress_box_->setVisible(false);

	if (!active_handle_)
		return;
	if (working_params_.morph_duration > 0.05f) {
		AnimeFilter::snapshot_layers_for_crossfade(active_handle_,
							   std::min(working_params_.morph_duration, 0.70f));
	}
	int removed = SceneAssetLoader::clear_managed_layers(active_handle_);

	auto clean_uis = strip_managed_names(split_source_list(working_params_.ui_bypass_sources));
	auto clean_blurbyp = strip_managed_names(split_source_list(working_params_.blur_bypass_sources));
	auto clean_mosaics = strip_managed_names(split_source_list(working_params_.mosaic_sources));
	auto clean_blurs = strip_managed_blurs(parse_layer_blur_map(working_params_.layer_blur_overrides));
	auto clean_exps = strip_managed_blurs(parse_layer_exposure_map(working_params_.layer_exposure_overrides));
	auto clean_lmosaics = strip_managed_blurs(parse_layer_mosaic_map(working_params_.layer_mosaic_overrides));
	working_params_.ui_bypass_sources = join_source_list(clean_uis);
	working_params_.blur_bypass_sources = join_source_list(clean_blurbyp);
	working_params_.mosaic_sources = join_source_list(clean_mosaics);
	working_params_.layer_blur_overrides = serialize_layer_blur_map(clean_blurs);
	working_params_.layer_exposure_overrides = serialize_layer_exposure_map(clean_exps);
	working_params_.layer_mosaic_overrides = serialize_layer_mosaic_map(clean_lmosaics);
	pushUiParamsToFilter(true, true);
	refreshSceneItems();

	if (preset_desc_label_) {
		preset_desc_label_->setText(
			removed > 0 ? LQ("已清理 %1 个由预设自动创建的 [OVFX] 图层（你的皮套与自有源未受影响）。",
					 "Removed %1 auto-created [OVFX] preset layers (your own sources untouched).")
					      .arg(removed)
				    : LQ("当前场景没有需要清理的 [OVFX] 预设图层。",
					 "No [OVFX] preset layers to clear in the current scene."));
		preset_desc_label_->setVisible(true);
	}
}

void OpticsDock::onOpenPresetStudioClicked()
{
	std::vector<PresetAssetLayer> seed = last_studio_layers_;
	if (seed.empty()) {
		const PresetEntry *cur = PresetManager::instance().find_by_id(working_params_.active_preset_id);
		if (cur && !cur->asset_layers.empty())
			seed = cur->asset_layers;
	}

	void *h = active_handle_;
	FxParams p = working_params_;
	PresetStudioDialog dlg(
		working_params_, seed,
		[h, p]() -> std::vector<PresetAssetLayer> {
			return h ? SceneAssetLoader::capture_current_scene_layers(h, p)
				 : std::vector<PresetAssetLayer>{};
		},
		this);

	dlg.exec();
	last_studio_layers_ = dlg.layers();

	if (dlg.actionResult() == PresetStudioDialog::ActionResult::SavedToLibrary) {
		PresetManager::instance().reload();
		refreshPresets();
		if (!dlg.savedPresetId().isEmpty()) {
			onPresetCardClicked(dlg.savedPresetId());
		}
	}
}

// =============================================================================
// Instance, Preset & Scene Item Sync
// =============================================================================

void OpticsDock::refreshInstances()
{
	syncing_ui_ = true;
	void *prev = active_handle_;
	instance_combo_->clear();

	auto list = AnimeFilter::list_instances();
	int restore_idx = -1;
	for (int i = 0; i < static_cast<int>(list.size()); ++i) {
		const auto &inf = list[i];
		QString text = QString("%1 · %2")
				       .arg(QString::fromStdString(inf.parent_name),
					    QString::fromStdString(inf.filter_name));
		instance_combo_->addItem(text, QVariant::fromValue(reinterpret_cast<quintptr>(inf.handle)));
		if (inf.handle == prev)
			restore_idx = i;
	}

	if (list.empty()) {
		active_handle_ = nullptr;
		instance_combo_->addItem(LQ("请给场景添加 RabbitFX 滤镜", "Add RabbitFX Filter to an OBS Scene"),
					 QVariant::fromValue<quintptr>(0));
	} else {
		int sel = restore_idx >= 0 ? restore_idx : 0;
		instance_combo_->setCurrentIndex(sel);
		active_handle_ = list[sel].handle;
	}
	syncing_ui_ = false;
	loadSelectedInstanceToUi();
}

void OpticsDock::refreshPresets()
{
	const auto &all = PresetManager::instance().presets();

	QString prev_pack = pack_filter_combo_->currentData().toString();
	pack_filter_combo_->blockSignals(true);
	pack_filter_combo_->clear();
	pack_filter_combo_->addItem(LQ("全部预设包", "All Preset Packs"), "__ALL__");
	std::set<std::string> packs;
	for (const auto &p : all)
		packs.insert(p.pack_name);
	int sel_pack = 0;
	int idx = 1;
	for (const auto &pk : packs) {
		QString qpk = QString::fromStdString(pk);
		pack_filter_combo_->addItem(qpk, qpk);
		if (qpk == prev_pack)
			sel_pack = idx;
		++idx;
	}
	pack_filter_combo_->setCurrentIndex(sel_pack);
	pack_filter_combo_->blockSignals(false);

	QString active_pack = pack_filter_combo_->currentData().toString();

	while (QLayoutItem *it = preset_grid_->takeAt(0)) {
		if (QWidget *w = it->widget()) {
			w->deleteLater();
		}
		delete it;
	}
	preset_cards_.clear();
	if (preset_desc_label_)
		preset_desc_label_->setVisible(false);

	for (const auto &entry : all) {
		if (active_pack != "__ALL__" && QString::fromStdString(entry.pack_name) != active_pack)
			continue;
		bool has_remote = std::any_of(entry.asset_layers.begin(), entry.asset_layers.end(),
					      [](const PresetAssetLayer &L) { return L.is_remote(); });
		auto *card = new PresetCardButton(QString::fromStdString(entry.id), QString::fromStdString(entry.name),
						  QString::fromStdString(entry.pack_name),
						  QString::fromStdString(entry.description), entry.is_builtin,
						  entry.params.light_color, entry.params.shadow_color,
						  preset_grid_host_, static_cast<int>(entry.asset_layers.size()),
						  has_remote);
		connect(card, &PresetCardButton::clicked, this, &OpticsDock::onPresetCardClicked);
		preset_cards_.push_back(card);
	}

	rebuildPresetCardGrid(current_preset_cols_ > 0 ? current_preset_cols_ : 1);
	updatePresetCardSelection();
	refreshSceneBindings();
}

void OpticsDock::refreshSceneItems()
{
	quick_char_combo_->blockSignals(true);
	quick_char_combo_->clear();
	quick_char_combo_->addItem(LQ("（未指定 — 点击选择皮套/角色源）", "(Unassigned — Select Character Source)"), "");

	while (QLayoutItem *it = layer_cards_layout_->takeAt(0)) {
		if (QWidget *w = it->widget())
			w->deleteLater();
		delete it;
	}
	layer_rows_.clear();

	if (active_handle_) {
		auto items = AnimeFilter::get_instance_scene_items(active_handle_);
		auto char_sel = split_source_list(working_params_.character_sources);
		auto ui_sel = split_source_list(working_params_.ui_bypass_sources);
		auto blur_byp_sel = split_source_list(working_params_.blur_bypass_sources);
		auto mosaic_sel = split_source_list(working_params_.mosaic_sources);
		auto blur_map = parse_layer_blur_map(working_params_.layer_blur_overrides);
		auto exposure_map = parse_layer_exposure_map(working_params_.layer_exposure_overrides);
		auto mosaic_map = parse_layer_mosaic_map(working_params_.layer_mosaic_overrides);

		auto contains = [](const std::vector<std::string> &v, const std::string &s) {
			return std::find(v.begin(), v.end(), s) != v.end();
		};

		int quick_sel_idx = 0;
		for (auto it = items.rbegin(); it != items.rend(); ++it) {
			QString qn = QString::fromStdString(it->name);

			quick_char_combo_->addItem(qn, qn);
			if (!char_sel.empty() && char_sel[0] == it->name && quick_sel_idx == 0) {
				quick_sel_idx = quick_char_combo_->count() - 1;
			}

			// Sleek per-layer dark card: Full-width Name + 4 Role Pills + [Blur / Light / Mosaic] Sliders
			auto *row_card = new QFrame(layer_cards_host_);
			row_card->setObjectName("ovfxLayerRowCard");
			row_card->setStyleSheet(
				"QFrame#ovfxLayerRowCard { background: #131722; border: 1px solid #242B3D; border-radius: 8px; }");
			auto *rlay = new QVBoxLayout(row_card);
			rlay->setContentsMargins(8, 7, 8, 7);
			rlay->setSpacing(5);

			// Row 1: Full-width layer name (never squished on narrow docks!)
			auto *name_lbl = new QLabel(qn);
			name_lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
			name_lbl->setToolTip(qn);
			name_lbl->setStyleSheet(
				it->visible ? "color: #F1F5F9; font-weight: bold; font-size: 11.5px; background: transparent;"
					    : "color: #64748B; font-size: 11.5px; background: transparent;");
			rlay->addWidget(name_lbl);

			// Row 2: 4 compact toggle pills [角色] [免特效] [免模糊] [马赛克]
			auto *tags_row = new QHBoxLayout();
			tags_row->setContentsMargins(0, 0, 0, 0);
			tags_row->setSpacing(4);

			auto *char_btn = new QPushButton(LQ("角色", "Char"));
			char_btn->setObjectName("ovfxTagChar");
			char_btn->setCheckable(true);
			char_btn->setChecked(contains(char_sel, it->name));
			char_btn->setFixedHeight(22);
			char_btn->setMinimumWidth(0);
			char_btn->setCursor(Qt::PointingHandCursor);
			char_btn->setToolTip(LQ("标记为角色主体层（下方归背景，上方归前景，角色本身不吃背景/前景虚化）",
						"Mark as Character subject (below = BG, above = FG; character stays sharp)"));

			auto *ui_btn = new QPushButton(LQ("免特效", "No FX"));
			ui_btn->setObjectName("ovfxTagUi");
			ui_btn->setCheckable(true);
			ui_btn->setChecked(contains(ui_sel, it->name));
			ui_btn->setFixedHeight(22);
			ui_btn->setMinimumWidth(0);
			ui_btn->setCursor(Qt::PointingHandCursor);
			ui_btn->setToolTip(LQ(
				"豁免滤镜特效：跳过光影、聚光灯、调色、辉光与鱼眼/CRT/故障畸变，保留原色（不勾选「免模糊」时仍可虚化）",
				"Bypass lighting, spotlight, grading, glow & creative FX (keeps original colors; can still blur unless Sharp is also on)"));

			const bool is_blur_exempt = contains(blur_byp_sel, it->name);
			auto *blur_bypass_btn = new QPushButton(LQ("免模糊", "Sharp"));
			blur_bypass_btn->setObjectName("ovfxTagBlur");
			blur_bypass_btn->setCheckable(true);
			blur_bypass_btn->setChecked(is_blur_exempt);
			blur_bypass_btn->setFixedHeight(22);
			blur_bypass_btn->setMinimumWidth(0);
			blur_bypass_btn->setCursor(Qt::PointingHandCursor);
			blur_bypass_btn->setToolTip(LQ(
				"豁免镜头模糊：跳过背景虚化、前景虚化与单层模糊，100% 保持清晰锐利（不勾选「免特效」时仍正常融入光影与特效）",
				"Bypass BG/FG & per-layer blur to stay 100% crisp (still receives lighting & grading unless No FX is also on)"));

			auto *mosaic_btn = new QPushButton(LQ("马赛克", "Mosaic"));
			mosaic_btn->setObjectName("ovfxTagMosaic");
			mosaic_btn->setCheckable(true);
			mosaic_btn->setChecked(contains(mosaic_sel, it->name));
			mosaic_btn->setFixedHeight(22);
			mosaic_btn->setMinimumWidth(0);
			mosaic_btn->setCursor(Qt::PointingHandCursor);
			mosaic_btn->setToolTip(LQ(
				"勾选后立即对该图层开启像素马赛克（自动切到「仅指定图层」，可用全局「🟩 马赛克」或下方独立滑条控块大小）",
				"Pixelate this specific layer (auto-selects Selected Layers mode; control block size globally or with the slider below)"));

			tags_row->addWidget(char_btn, 1);
			tags_row->addWidget(ui_btn, 1);
			tags_row->addWidget(blur_bypass_btn, 1);
			tags_row->addWidget(mosaic_btn, 1);
			rlay->addLayout(tags_row);

			// Row 3: Per-layer optical lens bokeh blur slider + direct editable numeric box
			const int sub_lbl_w = is_en() ? 38 : 28;
			auto *bot = new QHBoxLayout();
			bot->setContentsMargins(0, 0, 0, 0);
			bot->setSpacing(6);

			auto *bl_lbl = new QLabel(LQ("模糊", "Blur"));
			bl_lbl->setFixedWidth(sub_lbl_w);
			bl_lbl->setStyleSheet("color: #8B95AB; font-size: 11px; background: transparent;");

			auto *bl_slider = new NoWheelSlider(Qt::Horizontal);
			bl_slider->setRange(0, 360); // 0.0 .. 36.0 px (0.1 precision)
			bl_slider->setMinimumWidth(0);
			bl_slider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
			bl_slider->setToolTip(LQ("单独为该图层设置光学镜头散景模糊半径（双击恢复 0.0 px）",
						 "Per-layer optical aperture blur radius (double-click to reset to 0.0 px)"));

			auto *bl_spin = new NoWheelDoubleSpinBox();
			bl_spin->setRange(0.0, 36.0);
			bl_spin->setDecimals(1);
			bl_spin->setSingleStep(0.5);
			bl_spin->setSuffix(" px");
			bl_spin->setMaximumWidth(68);
			bl_spin->setMinimumWidth(56);

			float cur_blur = 0.0f;
			auto bit = blur_map.find(it->name);
			if (bit != blur_map.end())
				cur_blur = std::clamp(bit->second, 0.0f, 36.0f);
			bl_slider->setValue(static_cast<int>(std::lround(cur_blur * 10.0f)));
			bl_spin->setValue(static_cast<double>(cur_blur));
			bl_slider->setEnabled(!is_blur_exempt);
			bl_spin->setEnabled(!is_blur_exempt);

			bot->addWidget(bl_lbl);
			bot->addWidget(bl_slider, 1);
			bot->addWidget(bl_spin);
			rlay->addLayout(bot);

			// Row 4: Per-layer physical linear brightness (EV) slider + direct editable numeric box
			auto *br_row = new QHBoxLayout();
			br_row->setContentsMargins(0, 0, 0, 0);
			br_row->setSpacing(6);

			auto *br_lbl = new QLabel(LQ("明暗", "Light"));
			br_lbl->setFixedWidth(sub_lbl_w);
			br_lbl->setStyleSheet("color: #8B95AB; font-size: 11px; background: transparent;");

			auto *br_slider = new NoWheelSlider(Qt::Horizontal);
			br_slider->setRange(-300, 200); // -3.00 .. +2.00 EV (0.01 precision)
			br_slider->setMinimumWidth(0);
			br_slider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
			br_slider->setToolTip(LQ("单独调节该图层的明暗曝光，向左压暗、向右提亮（双击恢复 0.00 EV）",
						 "Adjust this layer's brightness independently (double-click to reset to 0.00 EV)"));

			auto *br_spin = new NoWheelDoubleSpinBox();
			br_spin->setRange(-3.0, 2.0);
			br_spin->setDecimals(2);
			br_spin->setSingleStep(0.05);
			br_spin->setSuffix(" EV");
			br_spin->setMaximumWidth(68);
			br_spin->setMinimumWidth(56);

			float cur_ev = 0.0f;
			auto eit = exposure_map.find(it->name);
			if (eit != exposure_map.end())
				cur_ev = std::clamp(eit->second, -3.0f, 2.0f);
			br_slider->setValue(static_cast<int>(std::lround(cur_ev * 100.0f)));
			br_spin->setValue(static_cast<double>(cur_ev));

			br_row->addWidget(br_lbl);
			br_row->addWidget(br_slider, 1);
			br_row->addWidget(br_spin);
			rlay->addLayout(br_row);

			// Row 5: Per-layer independent square mosaic slider + direct editable numeric box
			auto *ms_row = new QHBoxLayout();
			ms_row->setContentsMargins(0, 0, 0, 0);
			ms_row->setSpacing(6);

			auto *ms_lbl = new QLabel(LQ("打码", "Mosaic"));
			ms_lbl->setFixedWidth(sub_lbl_w);
			ms_lbl->setStyleSheet("color: #8B95AB; font-size: 11px; background: transparent;");

			auto *ms_slider = new NoWheelSlider(Qt::Horizontal);
			ms_slider->setRange(0, 64); // 0 .. 64 px
			ms_slider->setMinimumWidth(0);
			ms_slider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
			ms_slider->setToolTip(
				LQ("单独为该图层设置像素马赛克块大小，完全不影响其他图层（双击恢复 0 px）",
				   "Independent square pixel mosaic size for this layer only (double-click to reset to 0 px)"));

			auto *ms_spin = new NoWheelDoubleSpinBox();
			ms_spin->setRange(0.0, 64.0);
			ms_spin->setDecimals(0);
			ms_spin->setSingleStep(2.0);
			ms_spin->setSuffix(" px");
			ms_spin->setMaximumWidth(68);
			ms_spin->setMinimumWidth(56);

			float cur_mos = 0.0f;
			auto mit = mosaic_map.find(it->name);
			if (mit != mosaic_map.end())
				cur_mos = std::clamp(mit->second, 0.0f, 64.0f);
			ms_slider->setValue(static_cast<int>(std::lround(cur_mos)));
			ms_spin->setValue(static_cast<double>(cur_mos));

			ms_row->addWidget(ms_lbl);
			ms_row->addWidget(ms_slider, 1);
			ms_row->addWidget(ms_spin);
			rlay->addLayout(ms_row);

			layer_cards_layout_->addWidget(row_card);

			size_t row_idx = layer_rows_.size();
			layer_rows_.push_back({it->name, char_btn, ui_btn, blur_bypass_btn, mosaic_btn, bl_slider,
					       bl_spin, br_slider, br_spin, ms_slider, ms_spin});

			bl_slider->setResetCallback([this, row_idx]() { resetLayerBlurToDefault(row_idx); });
			br_slider->setResetCallback([this, row_idx]() { resetLayerExposureToDefault(row_idx); });
			ms_slider->setResetCallback([this, row_idx]() { resetLayerMosaicToDefault(row_idx); });

			connect(char_btn, &QPushButton::toggled, this, [this](bool) { onLayerSelectionChanged(); });
			connect(ui_btn, &QPushButton::toggled, this, [this](bool) { onLayerSelectionChanged(); });
			connect(blur_bypass_btn, &QPushButton::toggled, this, [this](bool) { onLayerSelectionChanged(); });
			connect(mosaic_btn, &QPushButton::toggled, this, [this](bool) { onLayerSelectionChanged(); });

			connect(bl_slider, &QSlider::valueChanged, this, [this, row_idx](int raw) {
				if (syncing_ui_ || row_idx >= layer_rows_.size())
					return;
				beginContinuousUndo();
				double val = static_cast<double>(raw) / 10.0;
				syncing_ui_ = true;
				layer_rows_[row_idx].blur_spin->setValue(val);
				syncing_ui_ = false;
				onLayerBlurChanged();
			});
			connect(bl_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
				[this, row_idx](double dv) {
					if (syncing_ui_ || row_idx >= layer_rows_.size())
						return;
					recordUndoPoint();
					syncing_ui_ = true;
					layer_rows_[row_idx].blur_slider->setValue(
						static_cast<int>(std::lround(dv * 10.0)));
					syncing_ui_ = false;
					onLayerBlurChanged();
				});

			connect(br_slider, &QSlider::valueChanged, this, [this, row_idx](int raw) {
				if (syncing_ui_ || row_idx >= layer_rows_.size())
					return;
				beginContinuousUndo();
				double val = static_cast<double>(raw) / 100.0;
				syncing_ui_ = true;
				layer_rows_[row_idx].bright_spin->setValue(val);
				syncing_ui_ = false;
				onLayerExposureChanged();
			});
			connect(br_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
				[this, row_idx](double dv) {
					if (syncing_ui_ || row_idx >= layer_rows_.size())
						return;
					recordUndoPoint();
					syncing_ui_ = true;
					layer_rows_[row_idx].bright_slider->setValue(
						static_cast<int>(std::lround(dv * 100.0)));
					syncing_ui_ = false;
					onLayerExposureChanged();
				});

			connect(ms_slider, &QSlider::valueChanged, this, [this, row_idx](int raw) {
				if (syncing_ui_ || row_idx >= layer_rows_.size())
					return;
				beginContinuousUndo();
				syncing_ui_ = true;
				layer_rows_[row_idx].mosaic_spin->setValue(static_cast<double>(raw));
				syncing_ui_ = false;
				onLayerMosaicChanged();
			});
			connect(ms_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
				[this, row_idx](double dv) {
					if (syncing_ui_ || row_idx >= layer_rows_.size())
						return;
					recordUndoPoint();
					syncing_ui_ = true;
					layer_rows_[row_idx].mosaic_slider->setValue(static_cast<int>(std::lround(dv)));
					syncing_ui_ = false;
					onLayerMosaicChanged();
				});
		}

		if (items.empty()) {
			auto *empty = new QLabel(LQ("当前场景暂无可见图层（或滤镜未添加到场景上）",
						    "No visible layers in this scene (or filter not attached to a Scene)"),
						 layer_cards_host_);
			empty->setWordWrap(true);
			empty->setAlignment(Qt::AlignCenter);
			empty->setStyleSheet(
				"QLabel { background: #131722; color: #7C879E; font-size: 11px; "
				"border: 1px dashed #2A3248; border-radius: 8px; padding: 12px 8px; }");
			layer_cards_layout_->addWidget(empty);
		}

		if (char_sel.size() > 1) {
			quick_char_combo_->addItem(
				LQ("（已多选 %1 个角色层）", "(%1 Character Layers Selected)").arg(char_sel.size()),
				"__MULTI__");
			quick_char_combo_->setCurrentIndex(quick_char_combo_->count() - 1);
		} else {
			quick_char_combo_->setCurrentIndex(quick_sel_idx);
		}
	} else {
		auto *empty = new QLabel(LQ("请先给 OBS 场景添加「RabbitFX」滤镜",
					    "Attach the 'RabbitFX' filter to an OBS Scene first"),
					 layer_cards_host_);
		empty->setWordWrap(true);
		empty->setAlignment(Qt::AlignCenter);
		empty->setStyleSheet(
			"QLabel { background: #131722; color: #7C879E; font-size: 11px; "
			"border: 1px dashed #2A3248; border-radius: 8px; padding: 12px 8px; }");
		layer_cards_layout_->addWidget(empty);
	}

	quick_char_combo_->blockSignals(false);
}

void OpticsDock::onQuickCharComboChanged(int idx)
{
	if (syncing_ui_ || !active_handle_ || idx < 0)
		return;
	QString val = quick_char_combo_->itemData(idx).toString();
	if (val == "__MULTI__")
		return;

	working_params_.character_sources = val.toStdString();
	pushUiParamsToFilter(false, true);
	syncLayerRowsFromParams(working_params_);
}

void OpticsDock::onLayerSelectionChanged()
{
	if (syncing_ui_ || !active_handle_)
		return;

	recordUndoPoint();

	const auto prev_mosaics = split_source_list(working_params_.mosaic_sources);

	std::vector<std::string> chars;
	std::vector<std::string> uis;
	std::vector<std::string> blur_byps;
	std::vector<std::string> mosaics;
	for (const auto &row : layer_rows_) {
		if (row.char_btn && row.char_btn->isChecked())
			chars.push_back(row.name);
		if (row.ui_btn && row.ui_btn->isChecked())
			uis.push_back(row.name);
		const bool b_ex = row.blur_bypass_btn && row.blur_bypass_btn->isChecked();
		if (b_ex)
			blur_byps.push_back(row.name);
		if (row.mosaic_btn && row.mosaic_btn->isChecked())
			mosaics.push_back(row.name);
		if (row.blur_slider)
			row.blur_slider->setEnabled(!b_ex);
		if (row.blur_spin)
			row.blur_spin->setEnabled(!b_ex);
	}

	working_params_.character_sources = join_source_list(chars);
	working_params_.ui_bypass_sources = join_source_list(uis);
	working_params_.blur_bypass_sources = join_source_list(blur_byps);
	working_params_.mosaic_sources = join_source_list(mosaics);

	// 1-click delight: checking a layer's Mosaic pill immediately switches target to "Selected Layers"
	// and bumps global mosaic block size to 16 px if it was 0!
	bool need_sync_global = false;
	if (mosaics.size() > prev_mosaics.size()) {
		if (working_params_.fx_mosaic_target != 3) {
			working_params_.fx_mosaic_target = 3;
			need_sync_global = true;
		}
		if (working_params_.fx_mosaic < 1.0f) {
			working_params_.fx_mosaic = 16.0f;
			need_sync_global = true;
		}
	}

	if (need_sync_global) {
		syncWidgetsFromParams(working_params_);
	}
	pushUiParamsToFilter(false, true);

	// Sync Tab 1 quick character dropdown without tearing down Tab 3 cards
	quick_char_combo_->blockSignals(true);
	int multi_idx = quick_char_combo_->findData("__MULTI__");
	if (multi_idx >= 0)
		quick_char_combo_->removeItem(multi_idx);
	if (chars.empty()) {
		quick_char_combo_->setCurrentIndex(0);
	} else if (chars.size() == 1) {
		int found = quick_char_combo_->findData(QString::fromStdString(chars[0]));
		quick_char_combo_->setCurrentIndex(found >= 0 ? found : 0);
	} else {
		quick_char_combo_->addItem(
			LQ("（已多选 %1 个角色层）", "(%1 Character Layers Selected)").arg(chars.size()), "__MULTI__");
		quick_char_combo_->setCurrentIndex(quick_char_combo_->count() - 1);
	}
	quick_char_combo_->blockSignals(false);
}

void OpticsDock::onLayerBlurChanged()
{
	if (syncing_ui_ || !active_handle_)
		return;

	std::unordered_map<std::string, float> bmap;
	for (const auto &row : layer_rows_) {
		if (!row.blur_spin)
			continue;
		float v = static_cast<float>(row.blur_spin->value());
		if (v > 0.05f)
			bmap[row.name] = v;
	}
	working_params_.layer_blur_overrides = serialize_layer_blur_map(bmap);
	pushUiParamsToFilter(false, false);
	scheduleDebouncedPersist();
}

void OpticsDock::onLayerExposureChanged()
{
	if (syncing_ui_ || !active_handle_)
		return;

	std::unordered_map<std::string, float> emap;
	for (const auto &row : layer_rows_) {
		if (!row.bright_spin)
			continue;
		float v = static_cast<float>(row.bright_spin->value());
		if (std::abs(v) > 0.005f)
			emap[row.name] = std::clamp(v, -3.0f, 2.0f);
	}
	working_params_.layer_exposure_overrides = serialize_layer_exposure_map(emap);
	pushUiParamsToFilter(false, false);
	scheduleDebouncedPersist();
}

void OpticsDock::onLayerMosaicChanged()
{
	if (syncing_ui_ || !active_handle_)
		return;

	std::unordered_map<std::string, float> mmap;
	for (const auto &row : layer_rows_) {
		if (!row.mosaic_spin)
			continue;
		float v = static_cast<float>(row.mosaic_spin->value());
		if (v > 0.5f)
			mmap[row.name] = std::clamp(v, 0.0f, 64.0f);
	}
	working_params_.layer_mosaic_overrides = serialize_layer_mosaic_map(mmap);
	pushUiParamsToFilter(false, false);
	scheduleDebouncedPersist();
}

void OpticsDock::onClearAllLayerBlurs()
{
	if (!active_handle_)
		return;
	recordUndoPoint();
	working_params_.layer_blur_overrides.clear();
	syncLayerRowsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::onClearAllLayerExposures()
{
	if (!active_handle_)
		return;
	recordUndoPoint();
	working_params_.layer_exposure_overrides.clear();
	syncLayerRowsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::onClearAllLayerMosaics()
{
	if (!active_handle_)
		return;
	recordUndoPoint();
	working_params_.mosaic_sources.clear();
	working_params_.layer_mosaic_overrides.clear();
	syncLayerRowsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

float OpticsDock::defaultValueForFloatRow(size_t idx) const
{
	if (idx >= float_rows_.size())
		return 0.0f;
	const auto &r = float_rows_[idx];
	const PresetEntry *entry = working_params_.active_preset_id.empty()
					   ? nullptr
					   : PresetManager::instance().find_by_id(working_params_.active_preset_id);
	if (entry) {
		return std::clamp(r.getter(entry->params), r.min_v, r.max_v);
	}
	const FxParams baseline = neutral_baseline_ ? make_neutral_reset_params() : FxParams{};
	return std::clamp(r.getter(baseline), r.min_v, r.max_v);
}

void OpticsDock::resetFloatSliderToDefault(size_t idx)
{
	if (syncing_ui_ || idx >= float_rows_.size())
		return;
	const auto &r = float_rows_[idx];
	const float def_v = defaultValueForFloatRow(idx);
	const float before_v = pending_undo_ ? r.getter(pending_undo_before_) : r.getter(working_params_);

	if (pending_undo_) {
		if (std::abs(before_v - def_v) < 1e-5f) {
			// Double-click started when already at default; discard the 1st-click nudge cleanly
			pending_undo_ = false;
			if (undo_commit_timer_)
				undo_commit_timer_->stop();
			r.setter(working_params_, def_v);
			syncWidgetsFromParams(working_params_);
			pushUiParamsToFilter(false, true);
			return;
		}
		r.setter(working_params_, def_v);
		syncWidgetsFromParams(working_params_);
		pushUiParamsToFilter(false, true);
		flushPendingUndo();
		return;
	}

	if (std::abs(before_v - def_v) < 1e-5f)
		return;

	recordUndoPoint();
	r.setter(working_params_, def_v);
	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::resetLayerBlurToDefault(size_t row_idx)
{
	if (syncing_ui_ || !active_handle_ || row_idx >= layer_rows_.size())
		return;
	const std::string &layer_name = layer_rows_[row_idx].name;
	auto before_map = parse_layer_blur_map(pending_undo_ ? pending_undo_before_.layer_blur_overrides
							     : working_params_.layer_blur_overrides);
	const float before_v = (before_map.count(layer_name) > 0) ? before_map[layer_name] : 0.0f;

	auto bmap = parse_layer_blur_map(working_params_.layer_blur_overrides);
	bmap.erase(layer_name);

	if (pending_undo_) {
		if (before_v <= 0.05f) {
			pending_undo_ = false;
			if (undo_commit_timer_)
				undo_commit_timer_->stop();
			working_params_.layer_blur_overrides = serialize_layer_blur_map(bmap);
			syncLayerRowsFromParams(working_params_);
			pushUiParamsToFilter(false, true);
			return;
		}
		working_params_.layer_blur_overrides = serialize_layer_blur_map(bmap);
		syncLayerRowsFromParams(working_params_);
		pushUiParamsToFilter(false, true);
		flushPendingUndo();
		return;
	}

	if (before_v <= 0.05f)
		return;

	recordUndoPoint();
	working_params_.layer_blur_overrides = serialize_layer_blur_map(bmap);
	syncLayerRowsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::resetLayerExposureToDefault(size_t row_idx)
{
	if (syncing_ui_ || !active_handle_ || row_idx >= layer_rows_.size())
		return;
	const std::string &layer_name = layer_rows_[row_idx].name;
	auto before_map = parse_layer_exposure_map(pending_undo_ ? pending_undo_before_.layer_exposure_overrides
								 : working_params_.layer_exposure_overrides);
	const float before_v = (before_map.count(layer_name) > 0) ? before_map[layer_name] : 0.0f;

	auto emap = parse_layer_exposure_map(working_params_.layer_exposure_overrides);
	emap.erase(layer_name);

	if (pending_undo_) {
		if (std::abs(before_v) <= 0.005f) {
			pending_undo_ = false;
			if (undo_commit_timer_)
				undo_commit_timer_->stop();
			working_params_.layer_exposure_overrides = serialize_layer_exposure_map(emap);
			syncLayerRowsFromParams(working_params_);
			pushUiParamsToFilter(false, true);
			return;
		}
		working_params_.layer_exposure_overrides = serialize_layer_exposure_map(emap);
		syncLayerRowsFromParams(working_params_);
		pushUiParamsToFilter(false, true);
		flushPendingUndo();
		return;
	}

	if (std::abs(before_v) <= 0.005f)
		return;

	recordUndoPoint();
	working_params_.layer_exposure_overrides = serialize_layer_exposure_map(emap);
	syncLayerRowsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::resetLayerMosaicToDefault(size_t row_idx)
{
	if (syncing_ui_ || !active_handle_ || row_idx >= layer_rows_.size())
		return;
	const std::string &layer_name = layer_rows_[row_idx].name;
	auto before_map = parse_layer_mosaic_map(pending_undo_ ? pending_undo_before_.layer_mosaic_overrides
							       : working_params_.layer_mosaic_overrides);
	const float before_v = (before_map.count(layer_name) > 0) ? before_map[layer_name] : 0.0f;

	auto mmap = parse_layer_mosaic_map(working_params_.layer_mosaic_overrides);
	mmap.erase(layer_name);

	if (pending_undo_) {
		if (before_v <= 0.5f) {
			pending_undo_ = false;
			if (undo_commit_timer_)
				undo_commit_timer_->stop();
			working_params_.layer_mosaic_overrides = serialize_layer_mosaic_map(mmap);
			syncLayerRowsFromParams(working_params_);
			pushUiParamsToFilter(false, true);
			return;
		}
		working_params_.layer_mosaic_overrides = serialize_layer_mosaic_map(mmap);
		syncLayerRowsFromParams(working_params_);
		pushUiParamsToFilter(false, true);
		flushPendingUndo();
		return;
	}

	if (before_v <= 0.5f)
		return;

	recordUndoPoint();
	working_params_.layer_mosaic_overrides = serialize_layer_mosaic_map(mmap);
	syncLayerRowsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::syncLayerRowsFromParams(const FxParams &p, QWidget *skip_widget)
{
	bool prev_sync = syncing_ui_;
	syncing_ui_ = true;
	auto char_sel = split_source_list(p.character_sources);
	auto ui_sel = split_source_list(p.ui_bypass_sources);
	auto blur_byp_sel = split_source_list(p.blur_bypass_sources);
	auto mosaic_sel = split_source_list(p.mosaic_sources);
	auto blur_map = parse_layer_blur_map(p.layer_blur_overrides);
	auto exposure_map = parse_layer_exposure_map(p.layer_exposure_overrides);
	auto mosaic_map = parse_layer_mosaic_map(p.layer_mosaic_overrides);

	auto contains = [](const std::vector<std::string> &v, const std::string &s) {
		return std::find(v.begin(), v.end(), s) != v.end();
	};

	for (const auto &row : layer_rows_) {
		if (row.char_btn && row.char_btn != skip_widget)
			row.char_btn->setChecked(contains(char_sel, row.name));
		if (row.ui_btn && row.ui_btn != skip_widget)
			row.ui_btn->setChecked(contains(ui_sel, row.name));
		const bool b_ex = contains(blur_byp_sel, row.name);
		if (row.blur_bypass_btn && row.blur_bypass_btn != skip_widget)
			row.blur_bypass_btn->setChecked(b_ex);
		if (row.mosaic_btn && row.mosaic_btn != skip_widget)
			row.mosaic_btn->setChecked(contains(mosaic_sel, row.name));
		float b = 0.0f;
		auto it = blur_map.find(row.name);
		if (it != blur_map.end())
			b = std::clamp(it->second, 0.0f, 36.0f);
		if (row.blur_slider && row.blur_slider != skip_widget) {
			row.blur_slider->setValue(static_cast<int>(std::lround(b * 10.0f)));
			row.blur_slider->setEnabled(!b_ex);
		}
		if (row.blur_spin && row.blur_spin != skip_widget) {
			row.blur_spin->setValue(static_cast<double>(b));
			row.blur_spin->setEnabled(!b_ex);
		}

		float ev = 0.0f;
		auto eit = exposure_map.find(row.name);
		if (eit != exposure_map.end())
			ev = std::clamp(eit->second, -3.0f, 2.0f);
		if (row.bright_slider && row.bright_slider != skip_widget) {
			row.bright_slider->setValue(static_cast<int>(std::lround(ev * 100.0f)));
		}
		if (row.bright_spin && row.bright_spin != skip_widget) {
			row.bright_spin->setValue(static_cast<double>(ev));
		}

		float mos = 0.0f;
		auto mit = mosaic_map.find(row.name);
		if (mit != mosaic_map.end())
			mos = std::clamp(mit->second, 0.0f, 64.0f);
		if (row.mosaic_slider && row.mosaic_slider != skip_widget) {
			row.mosaic_slider->setValue(static_cast<int>(std::lround(mos)));
		}
		if (row.mosaic_spin && row.mosaic_spin != skip_widget) {
			row.mosaic_spin->setValue(static_cast<double>(mos));
		}
	}
	syncing_ui_ = prev_sync;
}

void OpticsDock::loadSelectedInstanceToUi()
{
	if (!active_handle_ || !AnimeFilter::get_instance_params(active_handle_, working_params_)) {
		updateTelemetry();
		refreshSceneItems();
		return;
	}
	neutral_baseline_ = working_params_.active_preset_id.empty() && !working_params_.sculpture_enabled &&
			    !working_params_.depth_enabled && !working_params_.integration_enabled &&
			    !working_params_.light_fx_enabled && !working_params_.lens_enabled &&
			    !working_params_.color_enabled;
	syncWidgetsFromParams(working_params_);
	refreshSceneItems();
	updateTelemetry();
}

void OpticsDock::syncWidgetsFromParams(const FxParams &p, QWidget *skip_widget)
{
	syncing_ui_ = true;

	for (const auto &r : float_rows_) {
		float v = std::clamp(r.getter(p), r.min_v, r.max_v);
		if (r.slider != skip_widget) {
			float norm = (r.max_v > r.min_v) ? (v - r.min_v) / (r.max_v - r.min_v) : 0.0f;
			r.slider->setValue(static_cast<int>(std::lround(norm * 1000.0f)));
		}
		if (r.spin != skip_widget) {
			r.spin->setValue(static_cast<double>(v));
		}
	}
	for (const auto &r : bool_rows_) {
		if (r.toggle == skip_widget)
			continue;
		r.toggle->setChecked(r.getter(p));
	}
	for (const auto &r : color_rows_) {
		if (r.ctrl == skip_widget)
			continue;
		r.ctrl->setColor(r.getter(p));
	}

	if (ab_toggle_btn_ != skip_widget) {
		ab_toggle_btn_->setChecked(p.ab_compare_enabled);
		ab_slider_bar_->setVisible(p.ab_compare_enabled);
	}

	if (quality_combo_ && quality_combo_ != skip_widget) {
		int qidx = quality_combo_->findData(p.quality_tier);
		if (qidx >= 0)
			quality_combo_->setCurrentIndex(qidx);
	}

	if (cam_transition_combo_ && cam_transition_combo_ != skip_widget) {
		int cidx = cam_transition_combo_->findData(p.cam_transition_style);
		if (cidx >= 0)
			cam_transition_combo_->setCurrentIndex(cidx);
	}
	if (cam_motion_combo_ && cam_motion_combo_ != skip_widget) {
		int midx = cam_motion_combo_->findData(p.cam_motion_mode);
		if (midx >= 0)
			cam_motion_combo_->setCurrentIndex(midx);
	}
	if (cam_beat_audio_combo_ && cam_beat_audio_combo_ != skip_widget) {
		const QString ch = QString::fromStdString(p.cam_beat_audio_source.empty() ? "__TRACK_0__"
											  : p.cam_beat_audio_source);
		int bidx = cam_beat_audio_combo_->findData(ch);
		if (bidx < 0) {
			cam_beat_audio_combo_->addItem(LQ("🔊 %1（离线）", "🔊 %1 (Offline)").arg(ch), ch);
			bidx = cam_beat_audio_combo_->count() - 1;
		}
		cam_beat_audio_combo_->setCurrentIndex(bidx);
	}
	if (cam_beat_group_combo_ && cam_beat_group_combo_ != skip_widget) {
		int gidx = cam_beat_group_combo_->findData(p.cam_beat_group_size);
		if (gidx >= 0)
			cam_beat_group_combo_->setCurrentIndex(gidx);
	}
	if (cam_beat_switch_combo_ && cam_beat_switch_combo_ != skip_widget) {
		int sidx = cam_beat_switch_combo_->findData(p.cam_beat_switch_groups);
		if (sidx >= 0)
			cam_beat_switch_combo_->setCurrentIndex(sidx);
	}
	if (cam_beat_order_combo_ && cam_beat_order_combo_ != skip_widget) {
		int oidx = cam_beat_order_combo_->findData(p.cam_beat_order);
		if (oidx >= 0)
			cam_beat_order_combo_->setCurrentIndex(oidx);
	}
	updateBeatRuleHint();
	if (quick_mosaic_target_combo_ && quick_mosaic_target_combo_ != skip_widget) {
		int qmtidx = quick_mosaic_target_combo_->findData(p.fx_mosaic_target);
		if (qmtidx >= 0)
			quick_mosaic_target_combo_->setCurrentIndex(qmtidx);
	}
	if (mosaic_target_combo_ && mosaic_target_combo_ != skip_widget) {
		int mtidx = mosaic_target_combo_->findData(p.fx_mosaic_target);
		if (mtidx >= 0)
			mosaic_target_combo_->setCurrentIndex(mtidx);
	}
	if (cam_framing_widget_ && cam_framing_widget_ != skip_widget) {
		cam_framing_widget_->setCameraState(p.cam_pan_x, p.cam_pan_y, p.cam_zoom, p.cam_roll_deg,
						    p.cam_parallax);
	}

	if (lut_path_edit_)
		lut_path_edit_->setText(QString::fromStdString(p.lut_path));
	if (light_dial_ != skip_widget)
		updateLightDialFromParams(p);

	updatePresetCardSelection();
	updateCameraShotSelection();
	updateSceneContextUi();
	syncLayerRowsFromParams(p, skip_widget);

	syncing_ui_ = false;
}

void OpticsDock::updateLightDialFromParams(const FxParams &p)
{
	if (!light_dial_)
		return;
	light_dial_->setLightState(p.light_angle_deg, p.light_elevation, to_qcolor(p.light_color),
				   to_qcolor(p.shadow_color));
}

void OpticsDock::pushUiParamsToFilter(bool morph, bool persist)
{
	if (!active_handle_)
		return;
	if (persist && pending_persist_) {
		pending_persist_ = false;
		if (persist_timer_)
			persist_timer_->stop();
	}
	AnimeFilter::apply_params_to_instance(active_handle_, working_params_, morph, persist);
}

void OpticsDock::scheduleDebouncedPersist()
{
	pending_persist_ = true;
	if (persist_timer_)
		persist_timer_->start();
}

void OpticsDock::flushPendingPersist()
{
	if (!pending_persist_)
		return;
	pending_persist_ = false;
	if (persist_timer_)
		persist_timer_->stop();
	if (active_handle_)
		AnimeFilter::apply_params_to_instance(active_handle_, working_params_, false, true);
}

void OpticsDock::updateTelemetry()
{
	// Skip all UI/mutex polling & CSS repaints when dock is closed/hidden
	if (!isVisible())
		return;

	FilterInstanceInfo inf;
	int mode = 0;
	QString new_tel = "-- ms";
	if (active_handle_ && AnimeFilter::get_instance_info(active_handle_, inf)) {
		if (inf.is_scene_mode && inf.has_character_layer) {
			mode = 1;
		} else if (inf.is_scene_mode) {
			mode = 2;
		} else {
			mode = 3;
		}
		new_tel = QString("%1×%2 · %3ms").arg(inf.width).arg(inf.height).arg(inf.last_frame_ms, 0, 'f', 1);
	}

	// Only re-parse Qt stylesheet when pill status actually transitions (eliminates periodic CSS churn)
	if (mode != last_status_mode_) {
		last_status_mode_ = mode;
		if (mode == 0) {
			status_pill_->setText(LQ("未绑定场景滤镜", "No Filter"));
			status_pill_->setStyleSheet(
				"QLabel { padding: 2px 8px; border-radius: 9px; background: #232A3B; color: #94A3B8; font-size: 11px; }");
		} else if (mode == 1) {
			status_pill_->setText(LQ("已分层", "Layered"));
			status_pill_->setStyleSheet(
				"QLabel { padding: 2px 8px; border-radius: 9px; background: rgba(16, 185, 129, 0.18); "
				"color: #6EE7B7; border: 1px solid rgba(16, 185, 129, 0.35); font-size: 11px; font-weight: bold; }");
		} else if (mode == 2) {
			status_pill_->setText(LQ("待选角色源", "Pick Char"));
			status_pill_->setStyleSheet(
				"QLabel { padding: 2px 8px; border-radius: 9px; background: rgba(245, 158, 11, 0.18); "
				"color: #FCD34D; border: 1px solid rgba(245, 158, 11, 0.35); font-size: 11px; font-weight: bold; }");
		} else {
			status_pill_->setText(LQ("单源模式", "Single Source"));
			status_pill_->setStyleSheet(
				"QLabel { padding: 2px 8px; border-radius: 9px; background: rgba(56, 189, 248, 0.16); "
				"color: #7DD3FC; border: 1px solid rgba(56, 189, 248, 0.32); font-size: 11px; }");
		}
	}

	if (new_tel != last_telemetry_text_) {
		last_telemetry_text_ = new_tel;
		telemetry_label_->setText(new_tel);
	}
}

void OpticsDock::onResetCurrentPreset()
{
	if (!active_handle_)
		return;
	recordUndoPoint();
	const PresetEntry *entry = PresetManager::instance().find_by_id(working_params_.active_preset_id);
	FxParams next = entry ? entry->params : make_neutral_reset_params();
	next.character_sources = working_params_.character_sources;
	next.ui_bypass_sources = working_params_.ui_bypass_sources;
	next.blur_bypass_sources = working_params_.blur_bypass_sources;
	next.mosaic_sources = working_params_.mosaic_sources;
	next.layer_blur_overrides = working_params_.layer_blur_overrides;
	next.layer_exposure_overrides = working_params_.layer_exposure_overrides;
	next.layer_mosaic_overrides = working_params_.layer_mosaic_overrides;
	next.quality_tier = working_params_.quality_tier;
	next.ab_compare_enabled = working_params_.ab_compare_enabled;
	next.ab_split_pos = working_params_.ab_split_pos;
	next.morph_duration = working_params_.morph_duration;
	next.cam_enabled = working_params_.cam_enabled;
	next.cam_pan_x = working_params_.cam_pan_x;
	next.cam_pan_y = working_params_.cam_pan_y;
	next.cam_zoom = working_params_.cam_zoom;
	next.cam_roll_deg = working_params_.cam_roll_deg;
	next.cam_parallax = working_params_.cam_parallax;
	next.cam_dof_rack = working_params_.cam_dof_rack;
	next.cam_handheld = working_params_.cam_handheld;
	next.cam_motion_mode = working_params_.cam_motion_mode;
	next.cam_motion_speed = working_params_.cam_motion_speed;
	next.cam_motion_amp = working_params_.cam_motion_amp;
	next.cam_transition_style = working_params_.cam_transition_style;
	next.cam_transition_dur = working_params_.cam_transition_dur;
	next.cam_sync_preset_transition = working_params_.cam_sync_preset_transition;
	next.active_camera_shot_id = working_params_.active_camera_shot_id;
	next.cam_beat_enabled = working_params_.cam_beat_enabled;
	next.cam_beat_audio_source = working_params_.cam_beat_audio_source;
	next.cam_beat_group_size = working_params_.cam_beat_group_size;
	next.cam_beat_switch_groups = working_params_.cam_beat_switch_groups;
	next.cam_beat_sensitivity = working_params_.cam_beat_sensitivity;
	next.cam_beat_order = working_params_.cam_beat_order;
	neutral_baseline_ = (entry == nullptr);
	working_params_ = next;
	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(true, true);
}

void OpticsDock::onResetAllToClean()
{
	if (!active_handle_)
		return;
	++asset_req_gen_;
	asset_downloader_.cancel();
	if (dl_progress_box_)
		dl_progress_box_->setVisible(false);

	recordUndoPoint();
	if (working_params_.morph_duration > 0.05f) {
		AnimeFilter::snapshot_layers_for_crossfade(active_handle_,
							   std::min(working_params_.morph_duration, 0.65f));
	}
	int removed_layers = SceneAssetLoader::clear_managed_layers(active_handle_);

	FxParams next = make_neutral_reset_params();
	next.character_sources = working_params_.character_sources;
	next.ui_bypass_sources =
		join_source_list(strip_managed_names(split_source_list(working_params_.ui_bypass_sources)));
	next.blur_bypass_sources =
		join_source_list(strip_managed_names(split_source_list(working_params_.blur_bypass_sources)));
	next.quality_tier = working_params_.quality_tier;
	next.morph_duration = working_params_.morph_duration;
	next.cam_transition_style = working_params_.cam_transition_style;
	next.cam_transition_dur = working_params_.cam_transition_dur;
	next.cam_sync_preset_transition = working_params_.cam_sync_preset_transition;
	next.cam_beat_enabled = false;
	next.cam_beat_audio_source = working_params_.cam_beat_audio_source;
	next.cam_beat_group_size = working_params_.cam_beat_group_size;
	next.cam_beat_switch_groups = working_params_.cam_beat_switch_groups;
	next.cam_beat_sensitivity = working_params_.cam_beat_sensitivity;
	next.cam_beat_order = working_params_.cam_beat_order;
	neutral_baseline_ = true;
	working_params_ = next;
	if (preset_desc_label_) {
		preset_desc_label_->setText(
			removed_layers > 0
				? LQ("已一键重置所有参数并清理 %1 个预设图层，当前为干净原画（可点顶部「撤销」恢复参数）。",
				     "Reset all parameters and cleared %1 preset layers (click Undo to restore).")
					  .arg(removed_layers)
				: LQ("已一键重置所有参数与特效，当前为干净原画（可点顶部「撤销」恢复）。",
				     "Reset all parameters and effects back to clean original (click Undo to restore)."));
		preset_desc_label_->setVisible(true);
	}
	if (auto_adapt_hint_)
		auto_adapt_hint_->setVisible(false);
	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(working_params_.morph_duration > 0.05f, true);
	if (removed_layers > 0)
		refreshSceneItems();
}

// =============================================================================
// Multi-Scene Auto-Follow, 1-Click Attach & Per-Scene Preset Bindings
// =============================================================================

void OpticsDock::onObsSceneChanged()
{
	syncActiveObsScene(true);
	refreshSceneBindings();
}

void OpticsDock::onObsSceneListChanged()
{
	refreshInstances();
	refreshAudioSources();
	syncActiveObsScene(false);
	refreshSceneBindings();
}

void OpticsDock::syncActiveObsScene(bool apply_scene_binding)
{
	obs_source_t *cur_scene_src = obs_frontend_get_current_scene();
	if (!cur_scene_src) {
		last_obs_scene_name_.clear();
		active_scene_uses_nested_filter_ = false;
		if (quick_attach_btn_)
			quick_attach_btn_->setVisible(false);
		updateSceneContextUi();
		return;
	}

	const char *raw_nm = obs_source_get_name(cur_scene_src);
	const std::string scene_name(raw_nm ? raw_nm : "");
	const std::string collection = get_current_obs_collection_name();
	bool is_nested = false;
	void *scene_handle = AnimeFilter::find_filter_for_scene(cur_scene_src, &is_nested);
	obs_source_release(cur_scene_src);

	last_obs_scene_name_ = scene_name;
	active_scene_uses_nested_filter_ = is_nested;

	if (!scene_handle) {
		if (quick_attach_btn_) {
			quick_attach_btn_->setText(
				LQ("＋ 为当前场景「%1」开启 RabbitFX", "+ Enable RabbitFX on \"%1\"")
					.arg(QString::fromStdString(scene_name)));
			quick_attach_btn_->setVisible(true);
		}
		updateSceneContextUi();
		return;
	}

	if (quick_attach_btn_)
		quick_attach_btn_->setVisible(false);

	const bool follow = PresetManager::instance().auto_follow_scene();
	if (follow && scene_handle != active_handle_) {
		int found_idx = -1;
		if (instance_combo_) {
			for (int i = 0; i < instance_combo_->count(); ++i) {
				void *ih = reinterpret_cast<void *>(instance_combo_->itemData(i).value<quintptr>());
				if (ih == scene_handle) {
					found_idx = i;
					break;
				}
			}
		}
		if (found_idx < 0) {
			refreshInstances();
			if (instance_combo_) {
				for (int i = 0; i < instance_combo_->count(); ++i) {
					void *ih =
						reinterpret_cast<void *>(instance_combo_->itemData(i).value<quintptr>());
					if (ih == scene_handle) {
						found_idx = i;
						break;
					}
				}
			}
		}
		if (found_idx >= 0 && instance_combo_) {
			syncing_ui_ = true;
			instance_combo_->setCurrentIndex(found_idx);
			active_handle_ = scene_handle;
			syncing_ui_ = false;
			clearUndoHistory();
			loadSelectedInstanceToUi();
		}
	}

	// Apply per-scene bound preset smoothly if configured for this OBS scene
	if (apply_scene_binding && !scene_name.empty()) {
		const std::string bound_pid = PresetManager::instance().get_scene_preset(collection, scene_name);
		if (!bound_pid.empty()) {
			if (const PresetEntry *entry = PresetManager::instance().find_by_id(bound_pid)) {
				FxParams cur_p{};
				if (AnimeFilter::get_instance_params(scene_handle, cur_p) &&
				    cur_p.active_preset_id != entry->id) {
					const bool auto_assets =
						auto_load_assets_toggle_ && auto_load_assets_toggle_->isChecked();
					applyPresetToHandle(scene_handle, *entry, scene_handle == active_handle_,
							    auto_assets, false, true);
				}
			}
		}
	}

	updateSceneContextUi();
}

void OpticsDock::onAttachToCurrentSceneClicked()
{
	obs_source_t *cur_scene_src = obs_frontend_get_current_scene();
	if (!cur_scene_src)
		return;

	const FxParams *seed = active_handle_ ? &working_params_ : nullptr;
	void *new_handle = AnimeFilter::attach_filter_to_scene(cur_scene_src, seed, nullptr);
	obs_source_release(cur_scene_src);

	if (new_handle) {
		active_handle_ = new_handle;
		refreshInstances();
		syncActiveObsScene(true);
		refreshSceneBindings();
	}
}

void OpticsDock::onBindCurrentPresetToSceneClicked()
{
	if (!bind_scene_btn_)
		return;
	const std::string scene_name = get_current_obs_scene_name();
	if (scene_name.empty()) {
		bind_scene_btn_->setChecked(false);
		return;
	}
	const std::string col = get_current_obs_collection_name();
	const std::string cur_bound = PresetManager::instance().get_scene_preset(col, scene_name);
	const std::string cur_pid = working_params_.active_preset_id;

	if (!cur_pid.empty() && cur_bound == cur_pid) {
		// Unbind
		PresetManager::instance().set_scene_preset(col, scene_name, "");
	} else if (!cur_pid.empty()) {
		// Bind active preset to current OBS scene
		PresetManager::instance().set_scene_preset(col, scene_name, cur_pid);
	} else {
		bind_scene_btn_->setChecked(false);
		if (preset_desc_label_) {
			preset_desc_label_->setText(
				LQ("请先点击下方任意预设卡片（或先「保存」当前参数为预设），再点击绑定到当前场景。",
				   "Pick a preset card below (or click Save first) before binding it to this scene."));
			preset_desc_label_->setVisible(true);
		}
		return;
	}

	updateSceneContextUi();
	refreshSceneBindings();
}

void OpticsDock::updateSceneContextUi()
{
	if (!scene_context_label_ || !bind_scene_btn_)
		return;

	const std::string scene_name = last_obs_scene_name_.empty() ? get_current_obs_scene_name() : last_obs_scene_name_;
	if (scene_name.empty()) {
		scene_context_label_->setText(LQ("🎬 当前场景：--", "🎬 Active Scene: --"));
		bind_scene_btn_->setEnabled(false);
		bind_scene_btn_->setChecked(false);
		bind_scene_btn_->setText(LQ("📌 绑到此场景", "📌 Bind Scene"));
		return;
	}

	const QString qscene = QString::fromStdString(scene_name);
	QString mode_tag = active_scene_uses_nested_filter_ ? LQ(" (嵌套)", " (Nested)") : QString();
	scene_context_label_->setText(LQ("🎬 场景：%1%2", "🎬 Scene: %1%2").arg(qscene, mode_tag));

	const std::string col = get_current_obs_collection_name();
	const std::string bound_pid = PresetManager::instance().get_scene_preset(col, scene_name);
	const bool is_bound_to_cur = !bound_pid.empty() && bound_pid == working_params_.active_preset_id;

	bind_scene_btn_->setEnabled(!working_params_.active_preset_id.empty());
	bind_scene_btn_->setChecked(is_bound_to_cur);
	bind_scene_btn_->setText(is_bound_to_cur ? LQ("✓ 已绑定", "✓ Bound") : LQ("📌 绑到此场景", "📌 Bind Scene"));
}

void OpticsDock::refreshSceneBindings()
{
	if (!scene_bindings_layout_ || !scene_bindings_host_)
		return;

	while (QLayoutItem *it = scene_bindings_layout_->takeAt(0)) {
		if (QWidget *w = it->widget())
			w->deleteLater();
		delete it;
	}

	const std::string collection = get_current_obs_collection_name();
	const std::string active_scene_name = get_current_obs_scene_name();
	const auto bindings = PresetManager::instance().get_collection_scene_presets(collection);
	const auto &presets = PresetManager::instance().presets();

	struct obs_frontend_source_list scenes = {};
	obs_frontend_get_scenes(&scenes);

	if (scenes.sources.num == 0) {
		auto *empty = new QLabel(LQ("暂无 OBS 场景", "No OBS scenes found"), scene_bindings_host_);
		empty->setAlignment(Qt::AlignCenter);
		empty->setStyleSheet("color: #7C879E; font-size: 11px; padding: 8px;");
		scene_bindings_layout_->addWidget(empty);
		obs_frontend_source_list_free(&scenes);
		return;
	}

	for (size_t i = 0; i < scenes.sources.num; ++i) {
		obs_source_t *sc = scenes.sources.array[i];
		if (!sc)
			continue;
		const char *nm = obs_source_get_name(sc);
		if (!nm || !nm[0])
			continue;
		const std::string scene_name(nm);
		const bool is_active = (scene_name == active_scene_name);

		bool is_nested = false;
		void *flt_handle = AnimeFilter::find_filter_for_scene(sc, &is_nested);

		auto *card = new QFrame(scene_bindings_host_);
		card->setObjectName("ovfxSceneBindCard");
		card->setStyleSheet(
			is_active
				? "QFrame#ovfxSceneBindCard { background: rgba(56, 189, 248, 0.09); border: 1px solid #38BDF8; border-radius: 7px; }"
				: "QFrame#ovfxSceneBindCard { background: #131722; border: 1px solid #242B3D; border-radius: 7px; }");
		auto *clay = new QVBoxLayout(card);
		clay->setContentsMargins(7, 6, 7, 6);
		clay->setSpacing(4);

		auto *top = new QHBoxLayout();
		top->setContentsMargins(0, 0, 0, 0);
		top->setSpacing(5);

		auto *lbl = new QLabel((is_active ? "● " : "") + QString::fromStdString(scene_name));
		lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		lbl->setToolTip(QString::fromStdString(scene_name));
		lbl->setStyleSheet(is_active ? "color: #E0F2FE; font-weight: bold; font-size: 11.5px; background: transparent;"
					     : "color: #CBD5E1; font-size: 11.5px; background: transparent;");
		top->addWidget(lbl, 1);

		if (flt_handle && !is_nested) {
			auto *badge = new QLabel(LQ("独立滤镜", "Dedicated"));
			badge->setStyleSheet(
				"background: rgba(16, 185, 129, 0.18); color: #6EE7B7; font-size: 10px; "
				"padding: 1px 6px; border-radius: 6px;");
			top->addWidget(badge);
		} else if (flt_handle && is_nested) {
			auto *badge = new QLabel(LQ("嵌套共用", "Nested"));
			badge->setStyleSheet(
				"background: rgba(168, 85, 247, 0.22); color: #D8B4FE; font-size: 10px; "
				"padding: 1px 6px; border-radius: 6px;");
			top->addWidget(badge);
		} else {
			auto *add_btn = new QPushButton(LQ("+ 开启", "+ Add"));
			add_btn->setFixedHeight(20);
			add_btn->setCursor(Qt::PointingHandCursor);
			add_btn->setStyleSheet(
				"QPushButton { background: rgba(56, 189, 248, 0.18); color: #7DD3FC; "
				"border: 1px solid rgba(56, 189, 248, 0.40); border-radius: 5px; font-size: 10px; padding: 0 6px; }"
				"QPushButton:hover { background: rgba(56, 189, 248, 0.32); color: #FFFFFF; }");
			add_btn->setToolTip(LQ("一键为该场景添加 RabbitFX 滤镜（自动继承同名角色源）",
					       "Attach RabbitFX to this scene in 1 click (auto-matches character source)"));
			connect(add_btn, &QPushButton::clicked, this, [this, scene_name]() {
				obs_source_t *s = obs_get_source_by_name(scene_name.c_str());
				if (!s)
					return;
				const FxParams *seed = active_handle_ ? &working_params_ : nullptr;
				AnimeFilter::attach_filter_to_scene(s, seed, nullptr);
				obs_source_release(s);
				refreshInstances();
				syncActiveObsScene(false);
				QMetaObject::invokeMethod(this, "refreshSceneBindings", Qt::QueuedConnection);
			});
			top->addWidget(add_btn);
		}
		clay->addLayout(top);

		auto *cb = new NoWheelComboBox();
		configure_responsive_combo(cb);
		cb->setFixedHeight(24);
		cb->addItem(LQ("（不自动指定 — 保持独立）", "(Manual — Keep Independent)"), "");

		std::string current_pid;
		auto bit = bindings.find(scene_name);
		if (bit != bindings.end()) {
			current_pid = bit->second;
		} else if (flt_handle && !is_nested) {
			FxParams sp{};
			if (AnimeFilter::get_instance_params(flt_handle, sp))
				current_pid = sp.active_preset_id;
		}

		int sel_idx = 0;
		for (const auto &pe : presets) {
			QString title = QString::fromStdString(pe.name);
			if (!pe.pack_name.empty()) {
				title += QString("  [%1]").arg(QString::fromStdString(pe.pack_name));
			}
			cb->addItem(title, QString::fromStdString(pe.id));
			if (pe.id == current_pid)
				sel_idx = cb->count() - 1;
		}
		cb->setCurrentIndex(sel_idx);
		clay->addWidget(cb);

		connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
			[this, cb, scene_name, collection](int idx) {
				if (idx < 0)
					return;
				const std::string pid = cb->itemData(idx).toString().toStdString();
				PresetManager::instance().set_scene_preset(collection, scene_name, pid);

				if (!pid.empty()) {
					if (const PresetEntry *entry = PresetManager::instance().find_by_id(pid)) {
						obs_source_t *s = obs_get_source_by_name(scene_name.c_str());
						if (s) {
							bool nested = false;
							void *h = AnimeFilter::find_filter_for_scene(s, &nested);
							if (!h) {
								// Auto-attach RabbitFX so selecting a preset for ANY scene works out-of-the-box!
								const FxParams *seed =
									active_handle_ ? &working_params_ : nullptr;
								h = AnimeFilter::attach_filter_to_scene(
									s, seed, &entry->params);
								nested = false;
								refreshInstances();
							}
							obs_source_release(s);

							if (h) {
								const bool is_cur_scene =
									(scene_name == get_current_obs_scene_name());
								const bool auto_assets =
									auto_load_assets_toggle_ &&
									auto_load_assets_toggle_->isChecked();
								// For dedicated filters always apply immediately; for shared nested filters only apply when that scene is active
								if (!nested || is_cur_scene) {
									applyPresetToHandle(h, *entry,
											    h == active_handle_,
											    auto_assets,
											    h == active_handle_,
											    is_cur_scene);
								}
							}
						}
					}
				}
				updateSceneContextUi();
				QMetaObject::invokeMethod(this, "refreshSceneBindings", Qt::QueuedConnection);
			});

		scene_bindings_layout_->addWidget(card);
	}

	obs_frontend_source_list_free(&scenes);
}

void OpticsDock::onAutoAdaptClicked()
{
	if (!active_handle_)
		return;
	if (auto_adapt_hint_) {
		auto_adapt_hint_->setText(LQ("正在分析当前 OBS 画面光线与肤色...", "Analyzing live OBS lighting & tones..."));
		auto_adapt_hint_->setVisible(true);
	}

	void *req_handle = active_handle_;
	AnimeFilter::request_auto_adapt(req_handle, [req_handle](const FxParams &adapted, const std::string &summary) {
		if (!g_dock_instance)
			return;
		QString qsum = QString::fromStdString(summary);
		QMetaObject::invokeMethod(
			g_dock_instance,
			[req_handle, adapted, qsum]() {
				if (!g_dock_instance || g_dock_instance->active_handle_ != req_handle)
					return;
				g_dock_instance->recordUndoPoint();
				g_dock_instance->neutral_baseline_ = false;
				g_dock_instance->working_params_ = adapted;
				g_dock_instance->syncWidgetsFromParams(g_dock_instance->working_params_);
				g_dock_instance->pushUiParamsToFilter(true, true);
				if (g_dock_instance->auto_adapt_hint_) {
					g_dock_instance->auto_adapt_hint_->setText("✨ " + qsum);
					g_dock_instance->auto_adapt_hint_->setVisible(true);
				}
			},
			Qt::QueuedConnection);
	});
}

// =============================================================================
// Undo / Redo History Engine (Smart Drag Coalescing + Ctrl+Z / Ctrl+Y)
// =============================================================================

void OpticsDock::recordUndoPoint()
{
	flushPendingUndo();
	constexpr size_t kMaxHistory = 60;
	if (undo_stack_.size() >= kMaxHistory)
		undo_stack_.erase(undo_stack_.begin());
	undo_stack_.push_back(working_params_);
	redo_stack_.clear();
	updateUndoButtonState();
}

void OpticsDock::beginContinuousUndo()
{
	if (!pending_undo_) {
		pending_undo_before_ = working_params_;
		pending_undo_ = true;
		updateUndoButtonState();
	}
	if (undo_commit_timer_)
		undo_commit_timer_->start();
}

void OpticsDock::flushPendingUndo()
{
	if (!pending_undo_)
		return;
	if (undo_commit_timer_)
		undo_commit_timer_->stop();
	constexpr size_t kMaxHistory = 60;
	if (undo_stack_.size() >= kMaxHistory)
		undo_stack_.erase(undo_stack_.begin());
	undo_stack_.push_back(pending_undo_before_);
	redo_stack_.clear();
	pending_undo_ = false;
	updateUndoButtonState();
}

void OpticsDock::clearUndoHistory()
{
	if (undo_commit_timer_)
		undo_commit_timer_->stop();
	pending_undo_ = false;
	undo_stack_.clear();
	redo_stack_.clear();
	updateUndoButtonState();
}

void OpticsDock::updateUndoButtonState()
{
	if (!undo_btn_)
		return;
	const size_t count = undo_stack_.size() + (pending_undo_ ? 1 : 0);
	undo_btn_->setEnabled(count > 0);
	undo_btn_->setText(count > 0 ? LQ("↶ 撤销(%1)", "↶ Undo(%1)").arg(count) : LQ("↶ 撤销", "↶ Undo"));
}

void OpticsDock::onUndoClicked()
{
	if (!active_handle_)
		return;
	flushPendingUndo();
	if (undo_stack_.empty())
		return;

	redo_stack_.push_back(working_params_);
	working_params_ = undo_stack_.back();
	undo_stack_.pop_back();
	updateUndoButtonState();

	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::onRedoClicked()
{
	if (!active_handle_ || redo_stack_.empty())
		return;
	flushPendingUndo();

	undo_stack_.push_back(working_params_);
	working_params_ = redo_stack_.back();
	redo_stack_.pop_back();
	updateUndoButtonState();

	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::onImportPresetClicked()
{
	QString file = QFileDialog::getOpenFileName(
		this, LQ("导入 RabbitFX 预设或预设包", "Import RabbitFX Preset or Pack"), QString(),
		LQ("RabbitFX 预设/预设包 (*.ovfxpreset *.rfxpreset *.ovfxpack *.rfxpack *.zip *.json);;所有文件 (*.*)",
		   "RabbitFX Presets/Packs (*.ovfxpreset *.rfxpreset *.ovfxpack *.rfxpack *.zip *.json);;All Files (*.*)"));
	if (file.isEmpty())
		return;

	std::string msg;
	if (PresetManager::instance().import_preset_or_pack(file.toStdString(), msg)) {
		refreshPresets();
		QMessageBox::information(this, "RabbitFX", QString::fromStdString(msg));
	} else {
		QMessageBox::warning(this, LQ("导入失败", "Import Failed"), QString::fromStdString(msg));
	}
}

void OpticsDock::onSavePresetClicked()
{
	bool ok = false;
	QString name = QInputDialog::getText(this, LQ("保存自定义预设", "Save Custom Preset"),
					     LQ("请输入预设名称：", "Enter preset name:"), QLineEdit::Normal,
					     LQ("我的剧场影调", "My Cinema Look"), &ok);
	if (!ok || name.trimmed().isEmpty())
		return;

	QString safe_id = name.trimmed().toLower().replace(QRegularExpression("[^a-z0-9\\x{4e00}-\\x{9fff}]+"), "_");
	if (safe_id.isEmpty())
		safe_id = "custom_preset";

	PresetEntry e;
	e.id = "user_" + safe_id.toStdString();
	e.name = name.trimmed().toStdString();
	e.author = L("自定义", "Custom");
	e.pack_name = L("我的预设", "My Presets");
	e.category = L("自定义影调", "Custom Look");
	e.description = L("从 RabbitFX 摄影工作台保存", "Saved from RabbitFX Workbench");
	e.params = working_params_;

	QString dest = QDir(QString::fromStdString(PresetManager::instance().user_presets_dir()))
			       .filePath(safe_id + ".ovfxpreset");
	std::string err;
	if (PresetManager::instance().save_preset_file(e, dest.toStdString(), err)) {
		PresetManager::instance().reload();
		refreshPresets();
	} else {
		QMessageBox::warning(this, LQ("保存失败", "Save Failed"), QString::fromStdString(err));
	}
}

void OpticsDock::onExportPresetClicked()
{
	QString dest = QFileDialog::getSaveFileName(this, LQ("导出 .ovfxpreset 预设文件", "Export .ovfxpreset File"),
						    "my_cinema_look.ovfxpreset",
						    LQ("RabbitFX 预设 (*.ovfxpreset *.rfxpreset)",
						       "RabbitFX Preset (*.ovfxpreset *.rfxpreset)"));
	if (dest.isEmpty())
		return;

	QFileInfo fi(dest);
	PresetEntry e;
	e.id = fi.completeBaseName().toLower().toStdString();
	e.name = fi.completeBaseName().toStdString();
	e.author = L("创作者", "Creator");
	e.pack_name = L("创作者预设包", "Creator Pack");
	e.category = L("剧场影调", "Cinema");
	e.description = L("由 RabbitFX 导出的动画摄影预设", "Anime photography preset exported from RabbitFX");
	e.params = working_params_;

	std::string err;
	if (PresetManager::instance().save_preset_file(e, dest.toStdString(), err)) {
		QMessageBox::information(this, LQ("导出成功", "Export Succeeded"),
					 LQ("已导出预设文件：\n", "Preset file exported:\n") + dest);
	} else {
		QMessageBox::warning(this, LQ("导出失败", "Export Failed"), QString::fromStdString(err));
	}
}

void OpticsDock::onBrowseLutClicked()
{
	QString file = QFileDialog::getOpenFileName(this, LQ("选择 Adobe 3D LUT (.cube)", "Select Adobe 3D LUT (.cube)"),
						    QString(), "Adobe 3D LUT (*.cube)");
	if (file.isEmpty())
		return;
	recordUndoPoint();
	working_params_.lut_path = file.toStdString();
	if (working_params_.lut_strength <= 0.01f)
		working_params_.lut_strength = 0.75f;
	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

void OpticsDock::onClearLutClicked()
{
	recordUndoPoint();
	working_params_.lut_path.clear();
	working_params_.lut_strength = 0.0f;
	syncWidgetsFromParams(working_params_);
	pushUiParamsToFilter(false, true);
}

} // namespace ovfx
