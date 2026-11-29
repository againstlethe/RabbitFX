/*
 * RabbitFX - Visual Multi-Layer S3 / Cloud Scene Preset Creator Dialog
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#include "preset-studio-dialog.hpp"

#include "i18n.hpp"
#include "ui-widgets.hpp"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QRegularExpression>
#include <QScrollArea>
#include <QWheelEvent>

#include <algorithm>

namespace ovfx {

namespace {

class StudioNoWheelCombo : public QComboBox {
public:
	explicit StudioNoWheelCombo(QWidget *parent = nullptr) : QComboBox(parent) { setFocusPolicy(Qt::ClickFocus); }

protected:
	void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};

class StudioNoWheelSpin : public QDoubleSpinBox {
public:
	explicit StudioNoWheelSpin(QWidget *parent = nullptr) : QDoubleSpinBox(parent)
	{
		setFocusPolicy(Qt::ClickFocus);
		setButtonSymbols(QAbstractSpinBox::NoButtons);
		setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		setKeyboardTracking(false);
	}

protected:
	void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};

bool is_http_url(const QString &s)
{
	QString low = s.trimmed().toLower();
	return low.startsWith("https://") || low.startsWith("http://");
}

} // namespace

PresetStudioDialog::PresetStudioDialog(const FxParams &current_params,
				       const std::vector<PresetAssetLayer> &initial_layers,
				       CaptureSceneFn capture_scene_fn, QWidget *parent)
	: QDialog(parent),
	  base_params_(current_params),
	  layers_(initial_layers),
	  capture_scene_fn_(std::move(capture_scene_fn))
{
	setWindowTitle(LQ("制作多图层 S3 场景预设（背景 + 前景 + 光影一键交付）",
			  "Multi-Layer Cloud Scene Preset Studio (BG + FG + Lighting)"));
	setMinimumSize(680, 580);
	resize(760, 660);
	setModal(true);

	setStyleSheet(
		"QDialog { background: #101218; color: #E2E8F0; font-family: 'MiSans', 'MiSans VF', 'MiSans Normal', 'Microsoft YaHei UI', 'Segoe UI Emoji', sans-serif; }"
		"QLabel { color: #CBD5E1; background: transparent; }"
		"QLineEdit { background: #141822; color: #F1F5F9; border: 1px solid #283044; border-radius: 6px; "
		"padding: 4px 8px; font-size: 12px; }"
		"QLineEdit:focus { border-color: #38BDF8; background: #171D2B; }"
		"QComboBox { background: #141822; color: #F1F5F9; border: 1px solid #283044; border-radius: 6px; "
		"padding: 2px 7px; font-size: 11.5px; min-height: 24px; }"
		"QComboBox:hover { border-color: #4F6AF5; }"
		"QComboBox::drop-down { border: none; width: 16px; }"
		"QComboBox QAbstractItemView { background: #171B24; color: #F1F5F9; border: 1px solid #334155; "
		"selection-background-color: #3B5BDB; selection-color: #FFFFFF; outline: none; }"
		"QDoubleSpinBox { background: #11151F; color: #7DD3FC; font-size: 11px; font-weight: bold; "
		"font-family: Consolas, 'Segoe UI', monospace; padding: 2px 6px; border-radius: 5px; "
		"border: 1px solid #283044; min-height: 22px; }"
		"QDoubleSpinBox:focus { border-color: #38BDF8; color: #FFFFFF; }"
		"QPushButton { background: #1E2433; color: #E2E8F0; border: 1px solid #2D364B; border-radius: 6px; "
		"padding: 4px 10px; font-size: 12px; }"
		"QPushButton:hover { background: #262E42; border-color: #4F6AF5; color: #FFFFFF; }"
		"QPushButton#studioPrimary { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #5B7CFA, stop:1 #38BDF8); "
		"color: #FFFFFF; border: none; font-weight: bold; }"
		"QPushButton#studioPrimary:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #6C8BFF, stop:1 #56CCF2); }"
		"QPushButton#studioExport { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #7C3AED, stop:1 #3B82F6); "
		"color: #FFFFFF; border: none; font-weight: bold; }"
		"QPushButton#studioExport:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8B5CF6, stop:1 #60A5FA); }"
		"QPushButton#studioAddBg { background: rgba(56, 189, 248, 0.16); color: #7DD3FC; border: 1px solid rgba(56, 189, 248, 0.4); font-weight: bold; }"
		"QPushButton#studioAddBg:hover { background: rgba(56, 189, 248, 0.28); color: #FFFFFF; }"
		"QPushButton#studioAddFg { background: rgba(168, 85, 247, 0.18); color: #D8B4FE; border: 1px solid rgba(168, 85, 247, 0.42); font-weight: bold; }"
		"QPushButton#studioAddFg:hover { background: rgba(168, 85, 247, 0.30); color: #FFFFFF; }"
		"QPushButton#studioAddUi { background: rgba(245, 158, 11, 0.16); color: #FCD34D; border: 1px solid rgba(245, 158, 11, 0.4); font-weight: bold; }"
		"QPushButton#studioAddUi:hover { background: rgba(245, 158, 11, 0.28); color: #FFFFFF; }"
		"QPushButton#studioCapture { background: rgba(16, 185, 129, 0.16); color: #6EE7B7; border: 1px solid rgba(16, 185, 129, 0.4); font-weight: bold; }"
		"QPushButton#studioCapture:hover { background: rgba(16, 185, 129, 0.28); color: #FFFFFF; }"
		"QPushButton#studioDanger { background: #261B24; color: #FDA4AF; border: 1px solid #4C2836; padding: 2px 7px; font-size: 11px; }"
		"QPushButton#studioDanger:hover { background: #3B202E; border-color: #FB7185; color: #FFFFFF; }"
		"QScrollArea { background: transparent; border: none; }"
		"QScrollArea > QWidget > QWidget { background: transparent; }"
		"QScrollBar:vertical { background: transparent; width: 6px; margin: 2px 0; }"
		"QScrollBar::handle:vertical { background: #2E374C; border-radius: 3px; min-height: 24px; }"
		"QScrollBar::handle:vertical:hover { background: #4B5B7D; }"
		"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }");

	buildUi();

	if (layers_.empty()) {
		addEmptyLayer("bg");
		addEmptyLayer("fg");
	} else {
		rebuildLayerList();
	}
}

void PresetStudioDialog::buildUi()
{
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 14, 14, 14);
	root->setSpacing(10);

	// 1. Metadata card
	auto *meta_card = new StudioCard(
		LQ("一 · 场景预设基础信息", "1 · Preset Metadata"),
		LQ("导出后仅几 KB 的 .ovfxpreset 文件，买家导入后点一下卡片就会自动从 S3 下载缓存并按顺序摆好全部背景与前景图层。",
		   "Exports a lightweight .ovfxpreset file (a few KB). Users import and click once to auto-download, cache, and arrange all BG/FG layers in OBS."));
	auto *mlay = meta_card->bodyLayout();

	auto *row1 = new QHBoxLayout();
	row1->setSpacing(8);
	auto *n_lbl = new QLabel(LQ("预设名称", "Preset Name"));
	name_edit_ = new QLineEdit(LQ("我的云端多图层场景", "My Cloud Multi-Layer Scene"));
	name_edit_->setPlaceholderText(LQ("例如：樱花夜祭 · 完整场景", "e.g. Sakura Night · Complete Scene"));
	auto *p_lbl = new QLabel(LQ("所属系列/包名", "Pack Name"));
	pack_edit_ = new QLineEdit(LQ("我的场景预设包", "My Scene Pack"));
	pack_edit_->setPlaceholderText(LQ("例如：神社系列 Vol.1", "e.g. Shrine Series Vol.1"));
	row1->addWidget(n_lbl);
	row1->addWidget(name_edit_, 2);
	row1->addWidget(p_lbl);
	row1->addWidget(pack_edit_, 1);
	mlay->addLayout(row1);

	auto *row2 = new QHBoxLayout();
	row2->setSpacing(8);
	auto *a_lbl = new QLabel(LQ("作者 / 店铺", "Author"));
	author_edit_ = new QLineEdit(LQ("创作者", "Creator"));
	author_edit_->setPlaceholderText(LQ("例如：工作室名称", "e.g. Studio Name"));
	auto *d_lbl = new QLabel(LQ("画面简介", "Description"));
	desc_edit_ = new QLineEdit(LQ("含多图层背景与前景素材，一键自动载入并套用配套动画光影。",
				      "Includes multi-layer BG & FG assets with matching anime lighting."));
	desc_edit_->setPlaceholderText(LQ("展示在预设卡片上的简短说明", "Short summary shown on the preset card"));
	row2->addWidget(a_lbl);
	row2->addWidget(author_edit_, 1);
	row2->addWidget(d_lbl);
	row2->addWidget(desc_edit_, 2);
	mlay->addLayout(row2);

	root->addWidget(meta_card);

	// 2. Multi-layer manager card
	auto *layers_card = new StudioCard(LQ("二 · 多图层素材编排（支持无限添加背景层 / 前景层 / UI 置顶层）",
					      "2 · Multi-Layer Assets (Unlimited BG / FG / Topmost UI Layers)"));
	auto *llay = layers_card->bodyLayout();

	auto *toolbar = new QHBoxLayout();
	toolbar->setSpacing(6);

	auto *add_bg_btn = new QPushButton(LQ("+ 添加背景层", "+ Add BG"));
	add_bg_btn->setObjectName("studioAddBg");
	add_bg_btn->setFixedHeight(28);
	add_bg_btn->setCursor(Qt::PointingHandCursor);
	add_bg_btn->setToolTip(LQ("自动插入到买家角色/皮套图层下方（支持多层叠加）",
				  "Inserted below the character layer (supports multiple stacked layers)"));

	auto *add_fg_btn = new QPushButton(LQ("+ 添加前景层", "+ Add FG"));
	add_fg_btn->setObjectName("studioAddFg");
	add_fg_btn->setFixedHeight(28);
	add_fg_btn->setCursor(Qt::PointingHandCursor);
	add_fg_btn->setToolTip(LQ("自动插入到买家角色/皮套图层上方、弹幕UI下方（如花瓣/窗框/光效视频）",
				  "Inserted above the character layer and below chat/UI (petals, frames, light loops)"));

	auto *add_ui_btn = new QPushButton(LQ("+ 添加UI置顶层", "+ Add UI Top"));
	add_ui_btn->setObjectName("studioAddUi");
	add_ui_btn->setFixedHeight(28);
	add_ui_btn->setCursor(Qt::PointingHandCursor);
	add_ui_btn->setToolTip(LQ("插入到最顶层并自动设为滤镜豁免（如清晰边框/台标）",
				  "Placed on top and auto-exempt from filter grading & blur (overlays/frames)"));

	auto *capture_btn = new QPushButton(LQ("从当前 OBS 场景抓取", "Capture from OBS Scene"));
	capture_btn->setObjectName("studioCapture");
	capture_btn->setFixedHeight(28);
	capture_btn->setCursor(Qt::PointingHandCursor);
	capture_btn->setEnabled(static_cast<bool>(capture_scene_fn_));
	capture_btn->setToolTip(LQ("一键读取当前 OBS 场景中已排好的背景/前景图片与视频源（含独立模糊与混合模式）",
				   "Import existing non-character image & media layers from the current OBS scene"));

	toolbar->addWidget(add_bg_btn);
	toolbar->addWidget(add_fg_btn);
	toolbar->addWidget(add_ui_btn);
	toolbar->addStretch(1);
	toolbar->addWidget(capture_btn);
	llay->addLayout(toolbar);

	summary_label_ = new QLabel();
	summary_label_->setStyleSheet("color: #7DD3FC; font-size: 11.5px; background: transparent;");
	llay->addWidget(summary_label_);

	connect(add_bg_btn, &QPushButton::clicked, this, [this]() { addEmptyLayer("bg"); });
	connect(add_fg_btn, &QPushButton::clicked, this, [this]() { addEmptyLayer("fg"); });
	connect(add_ui_btn, &QPushButton::clicked, this, [this]() { addEmptyLayer("ui"); });
	connect(capture_btn, &QPushButton::clicked, this, &PresetStudioDialog::captureFromCurrentScene);

	auto *scroll = new QScrollArea();
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

	rows_host_ = new QWidget();
	rows_layout_ = new QVBoxLayout(rows_host_);
	rows_layout_->setContentsMargins(0, 2, 4, 4);
	rows_layout_->setSpacing(8);
	rows_layout_->addStretch(1);
	scroll->setWidget(rows_host_);

	llay->addWidget(scroll, 1);
	root->addWidget(layers_card, 1);

	// 3. Footer actions
	auto *note = new QLabel(LQ(
		"提示：导出时自动附带当前工作台的全部光影/色温/舞台/特效参数；填写 https:// S3 链接时仅写入云端 URL，不会泄露本机磁盘路径。",
		"Tip: Current lighting, grading, spotlight & FX settings are saved automatically. Using https:// URLs writes only cloud links without leaking local paths."));
	note->setWordWrap(true);
	note->setStyleSheet("color: #8B95AB; font-size: 11px;");
	root->addWidget(note);

	auto *foot = new QHBoxLayout();
	foot->setSpacing(8);

	auto *cancel_btn = new QPushButton(LQ("取消", "Cancel"));
	cancel_btn->setFixedHeight(34);
	cancel_btn->setCursor(Qt::PointingHandCursor);

	auto *export_btn = new QPushButton(LQ("导出 .ovfxpreset 交付文件", "Export .ovfxpreset"));
	export_btn->setObjectName("studioExport");
	export_btn->setFixedHeight(34);
	export_btn->setCursor(Qt::PointingHandCursor);

	auto *save_test_btn = new QPushButton(LQ("存入预设库并立即载入测试", "Save to Library & Load"));
	save_test_btn->setObjectName("studioPrimary");
	save_test_btn->setFixedHeight(34);
	save_test_btn->setCursor(Qt::PointingHandCursor);

	foot->addWidget(cancel_btn);
	foot->addStretch(1);
	foot->addWidget(export_btn);
	foot->addWidget(save_test_btn);
	root->addLayout(foot);

	connect(cancel_btn, &QPushButton::clicked, this, &QDialog::reject);
	connect(export_btn, &QPushButton::clicked, this, &PresetStudioDialog::onExportFileClicked);
	connect(save_test_btn, &QPushButton::clicked, this, &PresetStudioDialog::onSaveToLibraryClicked);
}

void PresetStudioDialog::syncRowsToLayers()
{
	if (row_widgets_.size() != layers_.size())
		return;
	for (size_t i = 0; i < layers_.size(); ++i) {
		const auto &rw = row_widgets_[i];
		auto &L = layers_[i];
		L.name = rw.name_edit->text().trimmed().toStdString();
		L.placement = rw.placement_combo->currentData().toString().toStdString();
		L.type = rw.type_combo->currentData().toString().toStdString();
		L.fit = rw.fit_combo->currentData().toString().toStdString();
		L.blend = rw.blend_combo->currentData().toString().toStdString();
		L.blur = static_cast<float>(rw.blur_spin->value());
		L.brightness = rw.bright_spin ? static_cast<float>(rw.bright_spin->value()) : 0.0f;
		L.loop = rw.loop_toggle->isChecked();

		QString src = rw.source_edit->text().trimmed();
		if (is_http_url(src)) {
			L.url = src.toStdString();
			L.local_path.clear();
		} else {
			L.url.clear();
			L.local_path = src.toStdString();
		}
	}
}

void PresetStudioDialog::updateRowSourceBadge(int index)
{
	if (index < 0 || index >= static_cast<int>(row_widgets_.size()))
		return;
	auto &rw = row_widgets_[index];
	QString src = rw.source_edit->text().trimmed();
	if (is_http_url(src)) {
		rw.source_badge->setText(LQ("☁ 云端 S3", "☁ Cloud URL"));
		rw.source_badge->setStyleSheet(
			"background: rgba(56, 189, 248, 0.18); color: #7DD3FC; font-size: 10.5px; font-weight: bold; "
			"padding: 2px 7px; border-radius: 6px;");
	} else if (!src.isEmpty()) {
		rw.source_badge->setText(LQ("📁 本地文件", "📁 Local File"));
		rw.source_badge->setStyleSheet(
			"background: rgba(245, 158, 11, 0.18); color: #FCD34D; font-size: 10.5px; font-weight: bold; "
			"padding: 2px 7px; border-radius: 6px;");
	} else {
		rw.source_badge->setText(LQ("待填地址", "Empty"));
		rw.source_badge->setStyleSheet(
			"background: rgba(148, 163, 184, 0.14); color: #94A3B8; font-size: 10.5px; "
			"padding: 2px 7px; border-radius: 6px;");
	}
}

void PresetStudioDialog::updateSummaryLabel()
{
	int bg = 0, fg = 0, ui = 0;
	for (const auto &L : layers_) {
		if (L.placement == "fg")
			++fg;
		else if (L.placement == "ui")
			++ui;
		else
			++bg;
	}
	if (summary_label_) {
		summary_label_->setText(
			LQ("当前共 %1 层：背景 %2 层 · 前景 %3 层 · UI置顶 %4 层（同类型按列表从上到下 = 场景从底到顶叠放）",
			   "Total %1 layers: BG %2 · FG %3 · Top UI %4 (list top-to-bottom = scene bottom-to-top)")
				.arg(layers_.size())
				.arg(bg)
				.arg(fg)
				.arg(ui));
	}
}

void PresetStudioDialog::rebuildLayerList()
{
	while (QLayoutItem *it = rows_layout_->takeAt(0)) {
		if (QWidget *w = it->widget())
			w->deleteLater();
		delete it;
	}
	row_widgets_.clear();

	if (layers_.empty()) {
		auto *empty = new QLabel(
			LQ("尚未添加图层。点击上方「+ 添加背景层」/「+ 添加前景层」，或「从当前 OBS 场景抓取」快速导入。",
			   "No layers yet. Click '+ Add BG' / '+ Add FG' above, or 'Capture from OBS Scene'."),
			rows_host_);
		empty->setWordWrap(true);
		empty->setAlignment(Qt::AlignCenter);
		empty->setStyleSheet(
			"QLabel { background: #131722; color: #7C879E; font-size: 12px; "
			"border: 1px dashed #2A3248; border-radius: 8px; padding: 20px 12px; }");
		rows_layout_->addWidget(empty);
		rows_layout_->addStretch(1);
		updateSummaryLabel();
		return;
	}

	for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
		const auto &L = layers_[i];
		auto *card = new QFrame(rows_host_);
		card->setObjectName("studioLayerCard");
		QString accent = (L.placement == "fg") ? "#A855F7" : (L.placement == "ui" ? "#F59E0B" : "#38BDF8");
		card->setStyleSheet(
			QString("QFrame#studioLayerCard { background: #131722; border: 1px solid #262E42; "
				"border-left: 3px solid %1; border-radius: 8px; }")
				.arg(accent));

		auto *clay = new QVBoxLayout(card);
		clay->setContentsMargins(10, 8, 10, 8);
		clay->setSpacing(6);

		// Line 1: Index + Source badge + Name + Placement + Up/Down/Delete
		auto *r1 = new QHBoxLayout();
		r1->setSpacing(6);

		auto *idx_lbl = new QLabel(QString("#%1").arg(i + 1));
		idx_lbl->setStyleSheet("color: #94A3B8; font-weight: bold; font-family: Consolas, monospace;");
		idx_lbl->setFixedWidth(24);

		auto *src_badge = new QLabel();

		auto *name_edit = new QLineEdit(QString::fromStdString(L.name));
		name_edit->setPlaceholderText(LQ("图层显示名（如：远景天空 / 前景樱花）",
						 "Layer display name (e.g. Night Sky / Falling Petals)"));

		auto *place_cb = new StudioNoWheelCombo();
		place_cb->addItem(LQ("背景层 (角色下方)", "BG (Below Character)"), "bg");
		place_cb->addItem(LQ("前景层 (角色上方)", "FG (Above Character)"), "fg");
		place_cb->addItem(LQ("UI 置顶豁免层", "UI Topmost (Exempt)"), "ui");
		int pidx = place_cb->findData(QString::fromStdString(L.placement));
		place_cb->setCurrentIndex(pidx >= 0 ? pidx : 0);

		auto *up_btn = new QPushButton("↑");
		up_btn->setFixedSize(26, 26);
		up_btn->setEnabled(i > 0);
		up_btn->setCursor(Qt::PointingHandCursor);
		up_btn->setToolTip(LQ("上移一层", "Move Up"));

		auto *dn_btn = new QPushButton("↓");
		dn_btn->setFixedSize(26, 26);
		dn_btn->setEnabled(i + 1 < static_cast<int>(layers_.size()));
		dn_btn->setCursor(Qt::PointingHandCursor);
		dn_btn->setToolTip(LQ("下移一层", "Move Down"));

		auto *del_btn = new QPushButton("✕");
		del_btn->setObjectName("studioDanger");
		del_btn->setFixedSize(26, 26);
		del_btn->setCursor(Qt::PointingHandCursor);
		del_btn->setToolTip(LQ("删除此图层", "Delete Layer"));

		r1->addWidget(idx_lbl);
		r1->addWidget(src_badge);
		r1->addWidget(name_edit, 2);
		r1->addWidget(place_cb, 1);
		r1->addWidget(up_btn);
		r1->addWidget(dn_btn);
		r1->addWidget(del_btn);
		clay->addLayout(r1);

		// Line 2: S3 URL or Local path + Browse local file button
		auto *r2 = new QHBoxLayout();
		r2->setSpacing(6);
		auto *u_lbl = new QLabel(LQ("素材地址", "Asset URL"));
		u_lbl->setStyleSheet("color: #94A3B8; font-size: 11px;");
		auto *src_edit = new QLineEdit(
			QString::fromStdString(!L.url.empty() ? L.url : L.local_path));
		src_edit->setPlaceholderText(LQ("粘贴 https:// S3 / R2 / CDN 公开或签名直链，或点右侧选择本地图片/视频...",
						"Paste https:// S3 / R2 / CDN direct URL, or pick a local image/video..."));
		auto *browse_btn = new QPushButton(LQ("选本地", "Browse"));
		browse_btn->setFixedSize(62, 26);
		browse_btn->setCursor(Qt::PointingHandCursor);
		browse_btn->setToolTip(LQ("选择本机图片/视频文件（用于离线打包 .ovfxpack 或本地快速测试）",
					  "Choose a local image or video file for offline packs or quick local testing"));

		r2->addWidget(u_lbl);
		r2->addWidget(src_edit, 1);
		r2->addWidget(browse_btn);
		clay->addLayout(r2);

		// Line 3: Type + Fit + Blend + Per-layer Blur + Loop
		auto *r3 = new QHBoxLayout();
		r3->setSpacing(6);

		auto *type_cb = new StudioNoWheelCombo();
		type_cb->addItem(LQ("自动识别", "Auto Type"), "auto");
		type_cb->addItem(LQ("图片素材", "Image"), "image");
		type_cb->addItem(LQ("循环视频", "Loop Video"), "video");
		int tidx = type_cb->findData(QString::fromStdString(L.type));
		type_cb->setCurrentIndex(tidx >= 0 ? tidx : 0);

		auto *fit_cb = new StudioNoWheelCombo();
		fit_cb->addItem(LQ("等比铺满 Cover", "Cover"), "cover");
		fit_cb->addItem(LQ("完整容纳 Contain", "Contain"), "contain");
		fit_cb->addItem(LQ("拉伸填满 Stretch", "Stretch"), "stretch");
		fit_cb->addItem(LQ("原始尺寸 None", "None"), "none");
		int fidx = fit_cb->findData(QString::fromStdString(L.fit));
		fit_cb->setCurrentIndex(fidx >= 0 ? fidx : 0);

		auto *blend_cb = new StudioNoWheelCombo();
		blend_cb->addItem(LQ("正常混合", "Normal"), "normal");
		blend_cb->addItem(LQ("叠加发光 Add", "Additive"), "add");
		blend_cb->addItem(LQ("滤色 Screen", "Screen"), "screen");
		blend_cb->addItem(LQ("正片叠底 Multiply", "Multiply"), "multiply");
		blend_cb->addItem(LQ("变亮 Lighten", "Lighten"), "lighten");
		blend_cb->addItem(LQ("变暗 Darken", "Darken"), "darken");
		int bidx = blend_cb->findData(QString::fromStdString(L.blend));
		blend_cb->setCurrentIndex(bidx >= 0 ? bidx : 0);

		auto *bl_lbl = new QLabel(LQ("模糊", "Blur"));
		bl_lbl->setStyleSheet("color: #94A3B8; font-size: 11px;");
		auto *blur_spin = new StudioNoWheelSpin();
		blur_spin->setRange(0.0, 36.0);
		blur_spin->setDecimals(1);
		blur_spin->setSingleStep(0.5);
		blur_spin->setSuffix(" px");
		blur_spin->setFixedWidth(66);
		blur_spin->setValue(std::clamp(static_cast<double>(L.blur), 0.0, 36.0));
		blur_spin->setToolTip(LQ("单独为该图层预设的镜头散景模糊半径（0 = 保持清晰）",
					 "Per-layer optical aperture blur radius (0 = sharp)"));

		auto *br_lbl = new QLabel(LQ("明暗", "Light"));
		br_lbl->setStyleSheet("color: #94A3B8; font-size: 11px;");
		auto *bright_spin = new StudioNoWheelSpin();
		bright_spin->setRange(-3.0, 2.0);
		bright_spin->setDecimals(2);
		bright_spin->setSingleStep(0.1);
		bright_spin->setSuffix(" EV");
		bright_spin->setFixedWidth(70);
		bright_spin->setValue(std::clamp(static_cast<double>(L.brightness), -3.0, 2.0));
		bright_spin->setToolTip(LQ("单独为该图层预设的明暗曝光（0.00 EV = 原始亮度）",
					   "Per-layer brightness exposure (0.00 EV = original)"));

		auto *lp_lbl = new QLabel(LQ("循环", "Loop"));
		lp_lbl->setStyleSheet("color: #94A3B8; font-size: 11px;");
		auto *loop_sw = new PillToggleSwitch();
		loop_sw->setChecked(L.loop);
		loop_sw->setToolTip(LQ("视频图层是否开启无缝循环播放", "Enable seamless looping for video layers"));

		r3->addWidget(type_cb);
		r3->addWidget(fit_cb);
		r3->addWidget(blend_cb);
		r3->addWidget(bl_lbl);
		r3->addWidget(blur_spin);
		r3->addWidget(br_lbl);
		r3->addWidget(bright_spin);
		r3->addWidget(lp_lbl);
		r3->addWidget(loop_sw);
		clay->addLayout(r3);

		rows_layout_->addWidget(card);
		row_widgets_.push_back({card, idx_lbl, src_badge, name_edit, place_cb, src_edit, type_cb, fit_cb,
					blend_cb, blur_spin, bright_spin, loop_sw});
		updateRowSourceBadge(i);

		connect(src_edit, &QLineEdit::textChanged, this, [this, i](const QString &) { updateRowSourceBadge(i); });
		connect(place_cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
			syncRowsToLayers();
			rebuildLayerList();
		});
		connect(browse_btn, &QPushButton::clicked, this, [this, i]() {
			QString file = QFileDialog::getOpenFileName(
				this, LQ("选择背景/前景图片或视频素材", "Select BG/FG Image or Video Asset"), QString(),
				LQ("图片与视频素材 (*.png *.jpg *.jpeg *.webp *.mp4 *.webm *.mov *.mkv *.gif);;所有文件 (*.*)",
				   "Images & Videos (*.png *.jpg *.jpeg *.webp *.mp4 *.webm *.mov *.mkv *.gif);;All Files (*.*)"));
			if (file.isEmpty() || i >= static_cast<int>(row_widgets_.size()))
				return;
			row_widgets_[i].source_edit->setText(file);
			if (row_widgets_[i].name_edit->text().trimmed().isEmpty() ||
			    row_widgets_[i].name_edit->text().startsWith("新") ||
			    row_widgets_[i].name_edit->text().startsWith("New ")) {
				row_widgets_[i].name_edit->setText(QFileInfo(file).completeBaseName());
			}
			updateRowSourceBadge(i);
		});
		connect(up_btn, &QPushButton::clicked, this, [this, i]() {
			syncRowsToLayers();
			if (i > 0 && i < static_cast<int>(layers_.size())) {
				std::swap(layers_[i], layers_[i - 1]);
				rebuildLayerList();
			}
		});
		connect(dn_btn, &QPushButton::clicked, this, [this, i]() {
			syncRowsToLayers();
			if (i >= 0 && i + 1 < static_cast<int>(layers_.size())) {
				std::swap(layers_[i], layers_[i + 1]);
				rebuildLayerList();
			}
		});
		connect(del_btn, &QPushButton::clicked, this, [this, i]() {
			syncRowsToLayers();
			if (i >= 0 && i < static_cast<int>(layers_.size())) {
				layers_.erase(layers_.begin() + i);
				rebuildLayerList();
			}
		});
	}

	rows_layout_->addStretch(1);
	updateSummaryLabel();
}

void PresetStudioDialog::addEmptyLayer(const std::string &placement)
{
	syncRowsToLayers();
	int count = 1;
	for (const auto &L : layers_) {
		if (L.placement == placement)
			++count;
	}
	PresetAssetLayer L;
	L.placement = placement;
	if (placement == "fg") {
		L.name = LS("新前景层 ", "New FG ") + std::to_string(count);
	} else if (placement == "ui") {
		L.name = LS("新UI边框 ", "New UI ") + std::to_string(count);
	} else {
		L.name = LS("新背景层 ", "New BG ") + std::to_string(count);
	}
	layers_.push_back(std::move(L));
	rebuildLayerList();
}

void PresetStudioDialog::captureFromCurrentScene()
{
	if (!capture_scene_fn_)
		return;
	auto captured = capture_scene_fn_();
	if (captured.empty()) {
		QMessageBox::information(
			this, LQ("未找到可抓取的图片/视频图层", "No Capturable Image/Video Layers Found"),
			LQ("当前 OBS 场景中未检测到除角色以外的图片源（image_source）或媒体源（ffmpeg_source）。\n"
			   "你可以直接点击上方「+ 添加背景层 / 前景层」手动粘贴 S3 链接！",
			   "No non-character image_source or ffmpeg_source items were found in the current OBS scene.\n"
			   "Click '+ Add BG / + Add FG' above to paste S3 / CDN URLs manually."));
		return;
	}
	layers_ = std::move(captured);
	rebuildLayerList();
}

bool PresetStudioDialog::buildValidatedEntry(PresetEntry &out, QString &err_out)
{
	syncRowsToLayers();

	QString qname = name_edit_->text().trimmed();
	if (qname.isEmpty()) {
		err_out = LQ("请先填写「预设名称」。", "Please enter a Preset Name first.");
		return false;
	}

	std::vector<PresetAssetLayer> valid_layers;
	for (const auto &L : layers_) {
		if (L.url.empty() && L.local_path.empty())
			continue;
		PresetAssetLayer copy = L;
		if (copy.name.empty()) {
			copy.name = (copy.placement == "fg")
					    ? ovfx::L("预设前景", "Preset FG")
					    : (copy.placement == "ui" ? ovfx::L("预设UI", "Preset UI")
								      : ovfx::L("预设背景", "Preset BG"));
		}
		valid_layers.push_back(std::move(copy));
	}

	if (valid_layers.empty()) {
		err_out = LQ("请至少为 1 个图层填写有效的 https:// S3 链接或选择本地素材文件。",
			     "Please provide a valid https:// URL or local file for at least 1 layer.");
		return false;
	}

	QString safe_id = qname.toLower().replace(QRegularExpression("[^a-z0-9\\x{4e00}-\\x{9fff}]+"), "_");
	while (safe_id.startsWith('_'))
		safe_id.remove(0, 1);
	if (safe_id.isEmpty())
		safe_id = "scene_preset";

	out = PresetEntry{};
	out.id = "scene_" + safe_id.toStdString();
	out.name = qname.toStdString();
	out.pack_name = pack_edit_->text().trimmed().isEmpty() ? L("我的场景预设包", "My Scene Pack")
							       : pack_edit_->text().trimmed().toStdString();
	out.author = author_edit_->text().trimmed().isEmpty() ? L("创作者", "Creator")
							      : author_edit_->text().trimmed().toStdString();
	out.category = L("多图层场景", "Multi-Layer Scene");
	out.description = desc_edit_->text().trimmed().toStdString();
	out.version = "2.0";
	out.asset_layers = std::move(valid_layers);
	out.params = base_params_;
	out.params.active_preset_id = out.id;
	return true;
}

void PresetStudioDialog::onSaveToLibraryClicked()
{
	PresetEntry entry;
	QString verr;
	if (!buildValidatedEntry(entry, verr)) {
		QMessageBox::warning(this, LQ("请补充必填项", "Missing Required Fields"), verr);
		return;
	}

	QString fname = QString::fromStdString(entry.id) + ".ovfxpreset";
	QString dest = QDir(QString::fromStdString(PresetManager::instance().user_presets_dir())).filePath(fname);

	std::string err;
	if (!PresetManager::instance().save_preset_file(entry, dest.toStdString(), err)) {
		QMessageBox::warning(this, LQ("保存失败", "Save Failed"), QString::fromStdString(err));
		return;
	}

	saved_preset_id_ = QString::fromStdString(entry.id);
	action_result_ = ActionResult::SavedToLibrary;
	accept();
}

void PresetStudioDialog::onExportFileClicked()
{
	PresetEntry entry;
	QString verr;
	if (!buildValidatedEntry(entry, verr)) {
		QMessageBox::warning(this, LQ("请补充必填项", "Missing Required Fields"), verr);
		return;
	}

	QString default_file = QString::fromStdString(entry.id) + ".ovfxpreset";
	QString dest = QFileDialog::getSaveFileName(this, LQ("导出多图层 S3 场景预设文件", "Export Cloud Scene Preset"),
						    default_file, LQ("RabbitFX 预设 (*.ovfxpreset)", "RabbitFX Preset (*.ovfxpreset)"));
	if (dest.isEmpty())
		return;

	std::string err;
	if (!PresetManager::instance().save_preset_file(entry, dest.toStdString(), err)) {
		QMessageBox::warning(this, LQ("导出失败", "Export Failed"), QString::fromStdString(err));
		return;
	}

	exported_file_path_ = dest;
	action_result_ = ActionResult::ExportedFile;

	QMessageBox::information(
		this, LQ("导出成功", "Export Succeeded"),
		LQ("已成功导出多图层场景预设文件（共包含 %1 个背景/前景图层）：\n%2\n\n"
		   "你可以直接将该 .ovfxpreset 发给买家，买家点击「导入预设包」后即可一键拉取全部图层与光影！",
		   "Exported multi-layer scene preset (%1 layers):\n%2\n\n"
		   "Share this lightweight .ovfxpreset file — users click 'Import Pack' to auto-fetch all layers & lighting!")
			.arg(entry.asset_layers.size())
			.arg(dest));
	accept();
}

} // namespace ovfx
