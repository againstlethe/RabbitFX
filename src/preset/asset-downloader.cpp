/*
 * RabbitFX - Async S3/CDN Asset Downloader & Local Cache Manager (WinHTTP)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#include "asset-downloader.hpp"

#include "../ui/i18n.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

#include <algorithm>
#include <thread>

namespace ovfx {

namespace {

QString sanitize_segment(const QString &raw, const QString &fallback)
{
	QString s = raw.trimmed();
	s.replace(QRegularExpression("[^a-zA-Z0-9._\\-\\x{4e00}-\\x{9fff}]+"), "_");
	while (s.startsWith('.') || s.startsWith('_'))
		s.remove(0, 1);
	return s.isEmpty() ? fallback : s;
}

QString compute_file_sha256(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return {};
	QCryptographicHash h(QCryptographicHash::Sha256);
	if (!h.addData(&f))
		return {};
	return QString::fromLatin1(h.result().toHex()).toLower();
}

QString derive_cache_filename(const PresetAssetLayer &layer, int index)
{
	if (!layer.filename.empty()) {
		return sanitize_segment(QString::fromStdString(layer.filename), QString("layer_%1.bin").arg(index));
	}
	QUrl u(QString::fromStdString(layer.url));
	QString base = QFileInfo(u.path()).fileName();
	QString ext = QFileInfo(base).suffix().toLower();
	if (base.isEmpty() || ext.isEmpty()) {
		// Deterministic short hash of URL so different signed URLs or query URLs cache uniquely
		QByteArray uh = QCryptographicHash::hash(QByteArray::fromStdString(layer.url), QCryptographicHash::Sha256)
					.toHex()
					.left(10);
		QString fallback_ext = layer.is_video() ? "mp4" : "png";
		return QString("asset_%1_%2.%3").arg(index).arg(QString::fromLatin1(uh), fallback_ext);
	}
	// Prefix with short URL hash so two layers with same basename (e.g. bg.mp4) on different S3 paths don't collide
	QByteArray uh = QCryptographicHash::hash(QByteArray::fromStdString(layer.url), QCryptographicHash::Sha256)
				.toHex()
				.left(8);
	return QString::fromLatin1(uh) + "_" + sanitize_segment(base, QString("layer_%1.%2").arg(index).arg(ext));
}

bool download_http_file_winhttp(const std::string &url_utf8, const QString &dest_path,
				const std::shared_ptr<std::atomic<bool>> &cancel_flag,
				const std::function<void(int)> &on_percent, std::string &err_out)
{
#ifdef _WIN32
	QString qurl = QString::fromStdString(url_utf8).trimmed();
	std::wstring wurl = qurl.toStdWString();

	URL_COMPONENTSW uc{};
	uc.dwStructSize = sizeof(uc);
	wchar_t host_buf[512] = {};
	wchar_t path_buf[4096] = {};
	uc.lpszHostName = host_buf;
	uc.dwHostNameLength = 512;
	uc.lpszUrlPath = path_buf;
	uc.dwUrlPathLength = 4096;

	if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
		err_out = LS("无效的 S3 / HTTP 素材地址：", "Invalid S3 / HTTP asset URL: ") + url_utf8;
		return false;
	}

	HINTERNET hSession = WinHttpOpen(L"RabbitFX/1.4.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
					 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!hSession) {
		err_out = L("初始化 Windows 网络组件 WinHTTP 失败。", "Failed to initialize Windows WinHTTP.");
		return false;
	}

	WinHttpSetTimeouts(hSession, 12000, 15000, 15000, 45000);

	HINTERNET hConnect = WinHttpConnect(hSession, uc.lpszHostName, uc.nPort, 0);
	if (!hConnect) {
		WinHttpCloseHandle(hSession);
		err_out = LS("无法连接到素材服务器：", "Could not connect to asset server: ") +
			  QString::fromWCharArray(uc.lpszHostName).toStdString();
		return false;
	}

	DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
	HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", uc.lpszUrlPath, nullptr, WINHTTP_NO_REFERER,
					    WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
	if (!hReq) {
		WinHttpCloseHandle(hConnect);
		WinHttpCloseHandle(hSession);
		err_out = L("创建 HTTP 请求失败。", "Failed to create HTTP request.");
		return false;
	}

	// Follow S3 / CDN redirects cleanly
	DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
	WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

	bool ok = false;
	QString part_path = dest_path + ".part";
	QFile out_file(part_path);

	if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
	    WinHttpReceiveResponse(hReq, nullptr)) {
		DWORD status = 0;
		DWORD status_sz = sizeof(status);
		WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
				    WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);

		if (status < 200 || status >= 300) {
			err_out = LS("云端素材下载失败（HTTP ", "Cloud asset download failed (HTTP ") +
				  std::to_string(status) + LS("）：", "): ") + url_utf8;
		} else {
			wchar_t cl_buf[64] = {};
			DWORD cl_sz = sizeof(cl_buf);
			uint64_t total_bytes = 0;
			if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
						cl_buf, &cl_sz, WINHTTP_NO_HEADER_INDEX)) {
				total_bytes = _wcstoui64(cl_buf, nullptr, 10);
			}

			QDir().mkpath(QFileInfo(dest_path).absolutePath());
			if (!out_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
				err_out = LS("无法写入本地缓存文件：", "Failed to write local cache file: ") +
					  dest_path.toStdString();
			} else {
				std::vector<char> buf(65536);
				uint64_t downloaded = 0;
				int last_pct = -1;
				ok = true;

				while (true) {
					if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) {
						ok = false;
						err_out = L("已取消下载", "Download cancelled");
						break;
					}
					DWORD avail = 0;
					if (!WinHttpQueryDataAvailable(hReq, &avail)) {
						ok = false;
						err_out = LS("网络读取中断（错误码 ", "Network read interrupted (error ") +
							  std::to_string(GetLastError()) + LS("）", ")");
						break;
					}
					if (avail == 0)
						break;

					DWORD to_read = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
					DWORD read = 0;
					if (!WinHttpReadData(hReq, buf.data(), to_read, &read)) {
						ok = false;
						err_out = LS("下载数据时连接断开（错误码 ", "Connection dropped while downloading (error ") +
							  std::to_string(GetLastError()) + LS("）", ")");
						break;
					}
					if (read == 0)
						break;

					if (out_file.write(buf.data(), read) != static_cast<qint64>(read)) {
						ok = false;
						err_out = L("本地磁盘写入失败，请检查空间。",
							    "Local disk write failed. Please check free space.");
						break;
					}
					downloaded += read;
					if (on_percent && total_bytes > 0) {
						int pct = static_cast<int>(
							std::min<uint64_t>(100, (downloaded * 100) / total_bytes));
						if (pct != last_pct) {
							last_pct = pct;
							on_percent(pct);
						}
					}
				}
				out_file.close();

				if (ok && downloaded == 0) {
					ok = false;
					err_out = LS("云端返回空文件：", "Remote server returned an empty file: ") + url_utf8;
				}
			}
		}
	} else {
		err_out = LS("请求云端素材失败（错误码 ", "Failed to request cloud asset (error ") +
			  std::to_string(GetLastError()) +
			  LS("），请检查网络或 S3 链接。", "). Please check network or S3/CDN URL.");
	}

	WinHttpCloseHandle(hReq);
	WinHttpCloseHandle(hConnect);
	WinHttpCloseHandle(hSession);

	if (ok) {
		QFile::remove(dest_path);
		if (!QFile::rename(part_path, dest_path)) {
			QFile::remove(part_path);
			err_out = LS("保存缓存文件失败：", "Failed to save cache file: ") + dest_path.toStdString();
			return false;
		}
		if (on_percent)
			on_percent(100);
		return true;
	} else {
		QFile::remove(part_path);
		return false;
	}
#else
	(void)url_utf8;
	(void)dest_path;
	(void)cancel_flag;
	(void)on_percent;
	err_out = L("当前平台不支持 WinHTTP 下载。", "WinHTTP download is not supported on this platform.");
	return false;
#endif
}

} // namespace

std::string AssetDownloader::cache_root_dir()
{
	QDir d(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
	QString path = d.filePath("rabbitfx/cache");
	QDir().mkpath(path);
	return path.toStdString();
}

void AssetDownloader::cancel()
{
	if (active_cancel_) {
		active_cancel_->store(true, std::memory_order_release);
		active_cancel_.reset();
	}
}

void AssetDownloader::fetch_layers_async(const std::string &preset_id, const std::vector<PresetAssetLayer> &layers,
					 AssetProgressCallback on_progress, AssetDoneCallback on_done)
{
	cancel();
	auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
	active_cancel_ = cancel_flag;

	std::string cache_base = cache_root_dir();

	std::thread([preset_id, layers, cache_base, cancel_flag, on_progress = std::move(on_progress),
		     on_done = std::move(on_done)]() {
		AssetBatchResult res;
		const int total = static_cast<int>(layers.size());
		QString preset_folder =
			QDir(QString::fromStdString(cache_base))
				.filePath(sanitize_segment(QString::fromStdString(preset_id), "shared"));
		QDir().mkpath(preset_folder);

		for (int i = 0; i < total; ++i) {
			if (cancel_flag->load(std::memory_order_acquire)) {
				res.cancelled = true;
				if (on_done)
					on_done(res);
				return;
			}

			const auto &L = layers[i];
			std::string resolved;

			// 1. Prefer existing local path (for .ovfxpack bundled offline assets or local testing)
			if (!L.local_path.empty() && QFileInfo::exists(QString::fromStdString(L.local_path))) {
				resolved = L.local_path;
				if (on_progress)
					on_progress(i + 1, total, L.name, 100);
			} else if (L.is_remote()) {
				QString fname = derive_cache_filename(L, i + 1);
				QString cached = QDir(preset_folder).filePath(fname);

				bool cache_hit = false;
				if (QFileInfo::exists(cached) && QFileInfo(cached).size() > 0) {
					if (L.sha256.empty()) {
						cache_hit = true;
					} else {
						cache_hit = (compute_file_sha256(cached).toStdString() == L.sha256);
					}
				}

				if (cache_hit) {
					resolved = cached.toStdString();
					if (on_progress)
						on_progress(i + 1, total, L.name, 100);
				} else {
					if (on_progress)
						on_progress(i + 1, total, L.name, 0);
					std::string err;
					bool dl_ok = download_http_file_winhttp(
						L.url, cached, cancel_flag,
						[&](int pct) {
							if (on_progress)
								on_progress(i + 1, total, L.name, pct);
						},
						err);
					if (cancel_flag->load(std::memory_order_acquire)) {
						res.cancelled = true;
						if (on_done)
							on_done(res);
						return;
					}
					if (!dl_ok) {
						res.ok = false;
						res.error_message = err;
						if (on_done)
							on_done(res);
						return;
					}
					if (!L.sha256.empty()) {
						QString got = compute_file_sha256(cached);
						if (got.toStdString() != L.sha256) {
							QFile::remove(cached);
							res.ok = false;
							res.error_message =
								LS("素材校验失败（SHA-256 不匹配）：",
								   "Asset integrity check failed (SHA-256 mismatch): ") +
								L.name;
							if (on_done)
								on_done(res);
							return;
						}
					}
					resolved = cached.toStdString();
				}
			} else {
				res.ok = false;
				res.error_message = LS("图层「", "Layer '") + L.name +
						    LS("」缺少有效的本地路径或 S3/HTTP 链接。",
						       "' is missing a valid local path or S3/HTTP URL.");
				if (on_done)
					on_done(res);
				return;
			}

			res.layers.push_back({L, resolved});
		}

		res.ok = true;
		if (on_done)
			on_done(res);
	}).detach();
}

} // namespace ovfx
