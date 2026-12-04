/*
 * RabbitFX v4 - 直播桥风自适应全中文 Qt6 动画摄影工作台 + 画面实时吸色
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include "../filter/anime-filter.hpp"
#include "../filter/fx-params.hpp"
#include "../preset/asset-downloader.hpp"
#include "light-dial-widget.hpp"
#include "ui-widgets.hpp"

#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <vector>

namespace ovfx {

class OpticsDock : public QWidget {
	Q_OBJECT

public:
	explicit OpticsDock(QWidget *parent = nullptr);
	~OpticsDock() override;

	static void register_dock();
	static void unregister_dock();
	static void show_dock();

public slots:
	void refreshInstances();
	void refreshPresets();
	void refreshSceneItems();
	void refreshSceneBindings();
	void refreshCameraShots();
	void refreshAudioSources();
	void triggerCameraShotHotkey(int slot);
	void onObsSceneChanged();
	void onObsSceneListChanged();
	void updateTelemetry();
	void updateBeatMonitor();

protected:
	void resizeEvent(QResizeEvent *event) override;

private:
	struct FloatRow {
		QSlider *slider = nullptr;
		QDoubleSpinBox *spin = nullptr;
		float min_v = 0.0f;
		float max_v = 1.0f;
		int decimals = 2;
		QString suffix;
		std::function<float(const FxParams &)> getter;
		std::function<void(FxParams &, float)> setter;
	};

	struct BoolRow {
		PillToggleSwitch *toggle = nullptr;
		std::function<bool(const FxParams &)> getter;
		std::function<void(FxParams &, bool)> setter;
	};

	struct ColorRow {
		ColorControlWidget *ctrl = nullptr;
		std::function<Color3(const FxParams &)> getter;
		std::function<void(FxParams &, const Color3 &)> setter;
	};

	struct LayerItemRow {
		std::string name;
		QPushButton *char_btn = nullptr;
		QPushButton *ui_btn = nullptr;          // 免特效（跳过滤镜/光影/聚光灯/调色/创意畸变）
		QPushButton *blur_bypass_btn = nullptr; // 免模糊（跳过背景/前景全局虚化及单层模糊）
		QPushButton *mosaic_btn = nullptr;      // 马赛克（指定参与全局马赛克的图层）
		QSlider *blur_slider = nullptr;
		QDoubleSpinBox *blur_spin = nullptr;
		QSlider *bright_slider = nullptr;
		QDoubleSpinBox *bright_spin = nullptr;
		QSlider *mosaic_slider = nullptr;
		QDoubleSpinBox *mosaic_spin = nullptr;
	};

	void buildUi();
	QWidget *buildQuickTab();
	QWidget *buildCameraTab();
	QWidget *buildFineTuneTab();
	QWidget *buildLayersAndSettingsTab();

	void addFloatSlider(QVBoxLayout *layout, const QString &label, float min_v, float max_v, int decimals,
			    std::function<float(const FxParams &)> getter,
			    std::function<void(FxParams &, float)> setter, const QString &tooltip = QString(),
			    const QString &suffix = QString());
	void addBoolToggle(QVBoxLayout *layout, const QString &label, std::function<bool(const FxParams &)> getter,
			   std::function<void(FxParams &, bool)> setter, const QString &tooltip = QString());
	void addColorRow(QVBoxLayout *layout, const QString &label, std::function<Color3(const FxParams &)> getter,
			 std::function<void(FxParams &, const Color3 &)> setter, const QString &tooltip = QString());

	void applyResponsiveLayout(int width);
	void rebuildPresetCardGrid(int columns);
	void rebuildPresetActionBar(bool compact);
	void updatePresetCardSelection();
	void updateCameraShotSelection();
	void applyCameraShotToHandle(void *handle, const CameraShot &shot, bool is_active_ui, bool record_undo);
	void onCameraShotCardClicked(const QString &shot_id);
	void onSaveCameraShotClicked();
	void onUpdateCameraShotClicked();
	void onResetCameraWideClicked();
	void onDeleteCameraShotClicked();
	void onResetDefaultCameraShotsClicked();
	void updateBeatRuleHint();

	void loadSelectedInstanceToUi();
	void pushUiParamsToFilter(bool morph = false, bool persist = true);
	void scheduleDebouncedPersist();
	void flushPendingPersist();
	void syncWidgetsFromParams(const FxParams &p, QWidget *skip_widget = nullptr);
	void updateLightDialFromParams(const FxParams &p);

	void onPresetCardClicked(const QString &preset_id);
	void applyPresetToHandle(void *handle, const PresetEntry &entry, bool is_active_ui, bool allow_assets,
				 bool record_undo, bool morph);
	void startLoadPresetAssets(void *target_handle, const PresetEntry &entry, bool is_active_ui);
	void onClearManagedLayersClicked();
	void onAttachToCurrentSceneClicked();
	void onBindCurrentPresetToSceneClicked();
	void syncActiveObsScene(bool apply_scene_binding);
	void updateSceneContextUi();
	void onOpenPresetStudioClicked();
	void onImportPresetClicked();
	void onSavePresetClicked();
	void onExportPresetClicked();
	void onResetCurrentPreset();
	void onResetAllToClean();
	void onAutoAdaptClicked();
	void onUndoClicked();
	void onRedoClicked();
	void onBrowseLutClicked();
	void onClearLutClicked();
	void onLayerSelectionChanged();
	void onLayerBlurChanged();
	void onLayerExposureChanged();
	void onLayerMosaicChanged();
	void onClearAllLayerBlurs();
	void onClearAllLayerExposures();
	void onClearAllLayerMosaics();
	void onQuickCharComboChanged(int idx);
	void onToggleLanguageClicked();
	void syncLayerRowsFromParams(const FxParams &p, QWidget *skip_widget = nullptr);

	float defaultValueForFloatRow(size_t idx) const;
	void resetFloatSliderToDefault(size_t idx);
	void resetLayerBlurToDefault(size_t row_idx);
	void resetLayerExposureToDefault(size_t row_idx);
	void resetLayerMosaicToDefault(size_t row_idx);

	// Undo / Redo history with smart continuous drag coalescing
	void recordUndoPoint();
	void beginContinuousUndo();
	void flushPendingUndo();
	void clearUndoHistory();
	void updateUndoButtonState();

	void *active_handle_ = nullptr;
	FxParams working_params_;
	bool syncing_ui_ = false;
	bool neutral_baseline_ = false;

	std::vector<FxParams> undo_stack_;
	std::vector<FxParams> redo_stack_;
	bool pending_undo_ = false;
	FxParams pending_undo_before_;
	QTimer *undo_commit_timer_ = nullptr;

	// Responsive layout breakpoints state
	int current_preset_cols_ = -1;
	int current_compact_actions_ = -1;
	int current_rig_vertical_ = -1;

	// Studio Header
	QVBoxLayout *root_layout_ = nullptr;
	QWidget *ui_container_ = nullptr;
	QPushButton *lang_btn_ = nullptr;
	QComboBox *instance_combo_ = nullptr;
	QPushButton *follow_scene_btn_ = nullptr;
	QPushButton *quick_attach_btn_ = nullptr;
	QPushButton *undo_btn_ = nullptr;
	QPushButton *ab_toggle_btn_ = nullptr;
	QWidget *ab_slider_bar_ = nullptr;
	QLabel *status_pill_ = nullptr;
	QLabel *telemetry_label_ = nullptr;
	SegmentedNavBar *nav_bar_ = nullptr;
	QStackedWidget *pages_stack_ = nullptr;

	// Tab 1: 一键出片
	QComboBox *quick_char_combo_ = nullptr;
	QComboBox *quick_mosaic_target_combo_ = nullptr;
	QPushButton *auto_adapt_btn_ = nullptr;
	QLabel *auto_adapt_hint_ = nullptr;
	QComboBox *pack_filter_combo_ = nullptr;
	QLabel *scene_context_label_ = nullptr;
	QPushButton *bind_scene_btn_ = nullptr;
	PillToggleSwitch *auto_load_assets_toggle_ = nullptr;
	QPushButton *clear_layers_btn_ = nullptr;
	QWidget *preset_grid_host_ = nullptr;
	QGridLayout *preset_grid_ = nullptr;
	std::vector<PresetCardButton *> preset_cards_;
	QWidget *dl_progress_box_ = nullptr;
	QLabel *dl_status_label_ = nullptr;
	QProgressBar *dl_progress_bar_ = nullptr;
	QLabel *preset_desc_label_ = nullptr;

	QGridLayout *preset_actions_grid_ = nullptr;
	QPushButton *import_btn_ = nullptr;
	QPushButton *studio_btn_ = nullptr;
	QPushButton *save_btn_ = nullptr;
	QPushButton *export_btn_ = nullptr;
	QPushButton *folder_btn_ = nullptr;

	AssetDownloader asset_downloader_;
	uint64_t asset_req_gen_ = 0;
	std::vector<PresetAssetLayer> last_studio_layers_;

	// Tab 2: 映画运镜与视差转场
	QGridLayout *camera_shot_grid_ = nullptr;
	std::vector<CameraShotCardButton *> camera_shot_cards_;
	QComboBox *cam_beat_audio_combo_ = nullptr;
	QComboBox *cam_beat_group_combo_ = nullptr;
	QComboBox *cam_beat_switch_combo_ = nullptr;
	QComboBox *cam_beat_order_combo_ = nullptr;
	QLabel *cam_beat_rule_hint_ = nullptr;
	BeatMonitorWidget *cam_beat_monitor_ = nullptr;
	QComboBox *cam_transition_combo_ = nullptr;
	QComboBox *cam_motion_combo_ = nullptr;
	CameraFramingWidget *cam_framing_widget_ = nullptr;

	// Tab 3: 精细打光
	QBoxLayout *rig_layout_ = nullptr;
	LightDialWidget *light_dial_ = nullptr;
	QLineEdit *lut_path_edit_ = nullptr;
	QComboBox *mosaic_target_combo_ = nullptr;

	// Tab 3: 图层与画质（含多场景预设绑定 + 单图层独立模糊与明暗）
	QWidget *scene_bindings_host_ = nullptr;
	QVBoxLayout *scene_bindings_layout_ = nullptr;
	QWidget *layer_cards_host_ = nullptr;
	QVBoxLayout *layer_cards_layout_ = nullptr;
	std::vector<LayerItemRow> layer_rows_;
	QComboBox *quality_combo_ = nullptr;

	std::string last_obs_scene_name_;
	bool active_scene_uses_nested_filter_ = false;

	// Bound controls (auto-synced across tabs & live eyedropper!)
	std::vector<FloatRow> float_rows_;
	std::vector<BoolRow> bool_rows_;
	std::vector<ColorRow> color_rows_;

	QTimer *telemetry_timer_ = nullptr;
	QTimer *beat_ui_timer_ = nullptr;
	QTimer *persist_timer_ = nullptr;
	bool pending_persist_ = false;
	int last_status_mode_ = -1;
	QString last_telemetry_text_;
};

void show_workbench_dock();

} // namespace ovfx
