/*
 * RabbitFX - Visual Multi-Layer S3 / Cloud Scene Preset Creator Dialog
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#pragma once

#include "../filter/fx-params.hpp"
#include "../preset/preset-manager.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <functional>
#include <vector>

namespace ovfx {

class PillToggleSwitch;

class PresetStudioDialog : public QDialog {
	Q_OBJECT

public:
	enum class ActionResult {
		Cancelled = 0,
		SavedToLibrary = 1,
		ExportedFile = 2,
	};

	using CaptureSceneFn = std::function<std::vector<PresetAssetLayer>()>;

	explicit PresetStudioDialog(const FxParams &current_params,
				    const std::vector<PresetAssetLayer> &initial_layers = {},
				    CaptureSceneFn capture_scene_fn = nullptr, QWidget *parent = nullptr);

	ActionResult actionResult() const { return action_result_; }
	QString savedPresetId() const { return saved_preset_id_; }
	QString exportedFilePath() const { return exported_file_path_; }
	std::vector<PresetAssetLayer> layers() const { return layers_; }

private:
	struct RowWidgets {
		QFrame *card = nullptr;
		QLabel *index_lbl = nullptr;
		QLabel *source_badge = nullptr;
		QLineEdit *name_edit = nullptr;
		QComboBox *placement_combo = nullptr;
		QLineEdit *source_edit = nullptr;
		QComboBox *type_combo = nullptr;
		QComboBox *fit_combo = nullptr;
		QComboBox *blend_combo = nullptr;
		QDoubleSpinBox *blur_spin = nullptr;
		QDoubleSpinBox *bright_spin = nullptr;
		PillToggleSwitch *loop_toggle = nullptr;
	};

	void buildUi();
	void rebuildLayerList();
	void syncRowsToLayers();
	void updateSummaryLabel();
	void updateRowSourceBadge(int index);

	void addEmptyLayer(const std::string &placement);
	void captureFromCurrentScene();
	bool buildValidatedEntry(PresetEntry &out, QString &err_out);
	void onSaveToLibraryClicked();
	void onExportFileClicked();

	FxParams base_params_;
	std::vector<PresetAssetLayer> layers_;
	CaptureSceneFn capture_scene_fn_;

	QLineEdit *name_edit_ = nullptr;
	QLineEdit *pack_edit_ = nullptr;
	QLineEdit *author_edit_ = nullptr;
	QLineEdit *desc_edit_ = nullptr;
	QLabel *summary_label_ = nullptr;
	QWidget *rows_host_ = nullptr;
	QVBoxLayout *rows_layout_ = nullptr;
	std::vector<RowWidgets> row_widgets_;

	ActionResult action_result_ = ActionResult::Cancelled;
	QString saved_preset_id_;
	QString exported_file_path_;
};

} // namespace ovfx
