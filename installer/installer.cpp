/*
 * RabbitFX - Native Windows x64 Self-Contained Dark Studio Installer for OBS Studio
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * Source Code: https://github.com/againstlethe/RabbitFX
 */

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "payload_manifest.hpp"

namespace fs = std::filesystem;

namespace {

constexpr wchar_t kWndClass[] = L"RabbitFXInstallerWnd";
constexpr wchar_t kAppName[] = L"RabbitFX";
constexpr wchar_t kUninstallRegPath[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\RabbitFX";
constexpr wchar_t kLegacyUninstallRegPath[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OBS-VTUBER-FX";
constexpr int kBaseW = 556;
constexpr int kBaseH = 444;

// Dark Studio palette matching the RabbitFX workbench UI
constexpr COLORREF kColBg = RGB(16, 18, 24);
constexpr COLORREF kColCard = RGB(23, 27, 36);
constexpr COLORREF kColCardBorder = RGB(37, 43, 59);
constexpr COLORREF kColTextMain = RGB(241, 245, 249);
constexpr COLORREF kColTextSub = RGB(148, 163, 184);
constexpr COLORREF kColTextMuted = RGB(100, 116, 139);
constexpr COLORREF kColAccentA = RGB(91, 124, 250);
constexpr COLORREF kColAccentB = RGB(56, 189, 248);
constexpr COLORREF kColAccentHover = RGB(110, 142, 255);
constexpr COLORREF kColBtnSec = RGB(30, 36, 51);
constexpr COLORREF kColBtnSecHover = RGB(40, 49, 70);
constexpr COLORREF kColBtnDanger = RGB(68, 28, 36);
constexpr COLORREF kColBtnDangerHover = RGB(98, 36, 48);
constexpr COLORREF kColOkBg = RGB(18, 56, 44);
constexpr COLORREF kColOkText = RGB(110, 231, 183);
constexpr COLORREF kColWarnBg = RGB(66, 46, 16);
constexpr COLORREF kColWarnText = RGB(252, 211, 77);

enum class ButtonId { None = 0, Primary, Uninstall, Close, CloseObs, LaunchObs, ToggleLang };

struct AppState {
	HINSTANCE hinst = nullptr;
	HWND hwnd = nullptr;
	HICON logo_icon = nullptr;
	UINT dpi = 96;

	bool lang_en = false;
	fs::path install_root;
	fs::path obs_exe_path;
	bool already_installed = false;
	bool obs_running = false;
	bool install_done = false;
	bool uninstall_done = false;
	bool busy = false;
	int progress = 0; // 0..100

	std::wstring status_text;
	std::wstring detail_text;

	RECT rc_primary{};
	RECT rc_uninstall{};
	RECT rc_close{};
	RECT rc_close_obs{};
	RECT rc_launch_obs{};
	RECT rc_lang{};
	ButtonId hovered = ButtonId::None;
	bool tracking_mouse = false;
};

AppState g_app;

inline const wchar_t *T(const wchar_t *zh, const wchar_t *en)
{
	return g_app.lang_en ? en : zh;
}

bool detect_default_lang_en()
{
#if defined(OVFX_DEFAULT_LANG_EN)
	return true;
#elif defined(OVFX_DEFAULT_LANG_ZH)
	return false;
#else
	LANGID lid = GetUserDefaultUILanguage();
	return PRIMARYLANGID(lid) != LANG_CHINESE;
#endif
}

std::wstring make_window_title()
{
	return std::wstring(kAppName) + T(L" 安装程序 v", L" Setup v") + kPayloadVersion;
}

void set_default_idle_status()
{
	if (g_app.install_done) {
		g_app.status_text = g_app.obs_running
					    ? T(L"安装完成！检测到 OBS 正在运行，请重启 OBS 后使用。",
						L"Installed! Please restart OBS Studio to load the update.")
					    : T(L"安装完成！现在打开 OBS Studio 即可添加「RabbitFX」滤镜。",
						L"Installed! Launch OBS Studio and add the 'RabbitFX' filter to a Scene.");
	} else if (g_app.uninstall_done) {
		g_app.status_text = g_app.obs_running
					    ? T(L"已卸载插件（请重启 OBS 完成清理）。",
						L"Uninstalled (restart OBS Studio to finish cleanup).")
					    : T(L"已彻底卸载 RabbitFX 插件。", L"RabbitFX plugin has been completely uninstalled.");
	} else {
		g_app.status_text = T(L"点击下方「一键安装」，自动部署到 OBS Studio 公共插件目录。",
				      L"Click Install below to deploy automatically into OBS Studio's shared plugins folder.");
	}
}

void save_ui_language_pref(bool en)
{
	PWSTR local_app = nullptr;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local_app)) && local_app) {
		std::error_code ec;
		fs::path pref = fs::path(local_app) / L"rabbitfx" / L"language.txt";
		CoTaskMemFree(local_app);
		fs::create_directories(pref.parent_path(), ec);
		HANDLE h = CreateFileW(pref.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
				       nullptr);
		if (h != INVALID_HANDLE_VALUE) {
			const char *val = en ? "en\n" : "zh\n";
			DWORD written = 0;
			WriteFile(h, val, 3, &written, nullptr);
			CloseHandle(h);
		}
	}
}

int sc(int px)
{
	return MulDiv(px, static_cast<int>(g_app.dpi), 96);
}

fs::path get_obs_plugins_base()
{
	PWSTR prog_data = nullptr;
	fs::path base = L"C:\\ProgramData";
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &prog_data)) && prog_data) {
		base = prog_data;
		CoTaskMemFree(prog_data);
	}
	return base / L"obs-studio" / L"plugins";
}

fs::path get_default_install_root()
{
	return get_obs_plugins_base() / L"rabbitfx";
}

std::vector<DWORD> find_process_pids(const wchar_t *exe_name)
{
	std::vector<DWORD> pids;
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snap == INVALID_HANDLE_VALUE)
		return pids;

	PROCESSENTRY32W pe{};
	pe.dwSize = sizeof(pe);
	if (Process32FirstW(snap, &pe)) {
		do {
			if (_wcsicmp(pe.szExeFile, exe_name) == 0) {
				pids.push_back(pe.th32ProcessID);
			}
		} while (Process32NextW(snap, &pe));
	}
	CloseHandle(snap);
	return pids;
}

bool is_process_running(const wchar_t *exe_name)
{
	return !find_process_pids(exe_name).empty();
}

fs::path query_running_obs_path()
{
	auto pids = find_process_pids(L"obs64.exe");
	for (DWORD pid : pids) {
		HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
		if (!hp)
			continue;
		wchar_t buf[MAX_PATH * 2] = {};
		DWORD sz = static_cast<DWORD>(std::size(buf));
		if (QueryFullProcessImageNameW(hp, 0, buf, &sz) && sz > 0) {
			CloseHandle(hp);
			return fs::path(buf);
		}
		CloseHandle(hp);
	}
	return {};
}

fs::path read_obs_path_from_reg(HKEY root, const wchar_t *subkey)
{
	HKEY hKey = nullptr;
	if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
		return {};
	wchar_t buf[MAX_PATH * 2] = {};
	DWORD sz = sizeof(buf);
	DWORD type = 0;
	fs::path out;
	if (RegQueryValueExW(hKey, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS &&
	    (type == REG_SZ || type == REG_EXPAND_SZ)) {
		std::error_code ec;
		fs::path cand = fs::path(buf) / L"bin" / L"64bit" / L"obs64.exe";
		if (fs::exists(cand, ec))
			out = cand;
	}
	RegCloseKey(hKey);
	return out;
}

fs::path locate_obs_executable()
{
	std::error_code ec;
	if (!g_app.obs_exe_path.empty() && fs::exists(g_app.obs_exe_path, ec))
		return g_app.obs_exe_path;

	if (auto running = query_running_obs_path(); !running.empty()) {
		g_app.obs_exe_path = running;
		return running;
	}
	if (auto r1 = read_obs_path_from_reg(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OBS Studio"); !r1.empty()) {
		g_app.obs_exe_path = r1;
		return r1;
	}
	if (auto r2 = read_obs_path_from_reg(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\OBS Studio"); !r2.empty()) {
		g_app.obs_exe_path = r2;
		return r2;
	}

	const wchar_t *candidates[] = {
		L"C:\\Program Files\\obs-studio\\bin\\64bit\\obs64.exe",
		L"D:\\Program Files\\obs-studio\\bin\\64bit\\obs64.exe",
		L"D:\\obs-studio\\bin\\64bit\\obs64.exe",
		L"E:\\obs-studio\\bin\\64bit\\obs64.exe",
		L"C:\\obs-studio\\bin\\64bit\\obs64.exe",
	};
	for (const wchar_t *c : candidates) {
		if (fs::exists(c, ec)) {
			g_app.obs_exe_path = c;
			return g_app.obs_exe_path;
		}
	}
	return {};
}

void refresh_environment_state()
{
	g_app.install_root = get_default_install_root();
	std::error_code ec;
	g_app.already_installed = fs::exists(g_app.install_root / L"bin" / L"64bit" / L"rabbitfx.dll", ec);
	g_app.obs_running = is_process_running(L"obs64.exe");
	if (g_app.obs_running) {
		auto p = query_running_obs_path();
		if (!p.empty())
			g_app.obs_exe_path = p;
	} else if (g_app.obs_exe_path.empty()) {
		locate_obs_executable();
	}
}

void do_close_obs_action()
{
	if (g_app.busy)
		return;
	auto pids = find_process_pids(L"obs64.exe");
	if (pids.empty()) {
		refresh_environment_state();
		g_app.status_text = T(L"当前未检测到正在运行的 OBS Studio。", L"OBS Studio is not currently running.");
		InvalidateRect(g_app.hwnd, nullptr, FALSE);
		return;
	}

	// Remember exact obs64.exe location before closing so "Launch OBS" works even for portable installs!
	if (auto p = query_running_obs_path(); !p.empty())
		g_app.obs_exe_path = p;

	g_app.busy = true;
	g_app.status_text = T(L"正在安全关闭 OBS Studio（保存场景配置中）...",
			      L"Closing OBS Studio gracefully (saving scene data)...");
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
	UpdateWindow(g_app.hwnd);

	// 1. Graceful WM_CLOSE to OBS top-level windows
	struct CloseCtx {
		const std::vector<DWORD> *pids;
	} cctx{&pids};
	EnumWindows(
		[](HWND w, LPARAM lp) -> BOOL {
			auto *ctx = reinterpret_cast<CloseCtx *>(lp);
			DWORD wpid = 0;
			GetWindowThreadProcessId(w, &wpid);
			if (std::find(ctx->pids->begin(), ctx->pids->end(), wpid) != ctx->pids->end()) {
				PostMessageW(w, WM_CLOSE, 0, 0);
			}
			return TRUE;
		},
		reinterpret_cast<LPARAM>(&cctx));

	for (int i = 0; i < 35; ++i) {
		if (!is_process_running(L"obs64.exe"))
			break;
		Sleep(100);
	}

	// 2. If still running (e.g. minimized to tray or blocked by dialog), ask before force-closing
	auto remain = find_process_pids(L"obs64.exe");
	if (!remain.empty()) {
		int ans = MessageBoxW(
			g_app.hwnd,
			T(L"OBS Studio 仍在后台运行（可能最小化到了右下角托盘或有未关闭的弹窗）。\n是否立即强制结束 OBS 进程？",
			  L"OBS Studio is still running (it may be minimized to the system tray or showing a dialog).\nForce-close OBS Studio now?"),
			T(L"关闭 OBS Studio", L"Close OBS Studio"), MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON1);
		if (ans == IDYES) {
			for (DWORD pid : remain) {
				if (HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
					TerminateProcess(hp, 0);
					CloseHandle(hp);
				}
			}
			for (int i = 0; i < 20; ++i) {
				if (!is_process_running(L"obs64.exe"))
					break;
				Sleep(100);
			}
		}
	}

	g_app.busy = false;
	refresh_environment_state();
	g_app.status_text = g_app.obs_running
				    ? T(L"OBS Studio 仍在运行，可手动退出后再更新。",
					L"OBS Studio is still running. You may exit it manually before updating.")
				    : T(L"已关闭 OBS Studio，现在可以安全安装或点「启动 OBS」重新打开。",
					L"OBS Studio closed. You can safely install now or click Launch OBS.");
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void do_launch_obs_action()
{
	if (g_app.busy)
		return;
	auto pids = find_process_pids(L"obs64.exe");
	if (!pids.empty()) {
		struct ShowCtx {
			const std::vector<DWORD> *pids;
		} sctx{&pids};
		EnumWindows(
			[](HWND w, LPARAM lp) -> BOOL {
				auto *ctx = reinterpret_cast<ShowCtx *>(lp);
				DWORD wpid = 0;
				GetWindowThreadProcessId(w, &wpid);
				if (IsWindowVisible(w) &&
				    std::find(ctx->pids->begin(), ctx->pids->end(), wpid) != ctx->pids->end()) {
					if (IsIconic(w))
						ShowWindow(w, SW_RESTORE);
					SetForegroundWindow(w);
					return FALSE;
				}
				return TRUE;
			},
			reinterpret_cast<LPARAM>(&sctx));
		g_app.status_text = T(L"OBS Studio 已在运行中（已切换到前台）。",
				      L"OBS Studio is already running (brought to front).");
		InvalidateRect(g_app.hwnd, nullptr, FALSE);
		return;
	}

	fs::path exe = locate_obs_executable();
	if (exe.empty()) {
		MessageBoxW(
			g_app.hwnd,
			T(L"未能自动找到 obs64.exe 的安装路径。\n请手动从桌面或开始菜单启动 OBS Studio。",
			  L"Could not locate obs64.exe automatically.\nPlease launch OBS Studio from your Desktop or Start Menu."),
			T(L"未找到 OBS Studio", L"OBS Studio Not Found"), MB_ICONWARNING | MB_OK);
		return;
	}

	std::wstring work_dir = exe.parent_path().wstring();
	HINSTANCE res = ShellExecuteW(g_app.hwnd, L"open", exe.c_str(), nullptr, work_dir.c_str(), SW_SHOWNORMAL);
	if (reinterpret_cast<INT_PTR>(res) <= 32) {
		MessageBoxW(g_app.hwnd, (std::wstring(T(L"启动 OBS Studio 失败：\n", L"Failed to launch OBS Studio:\n")) + exe.wstring()).c_str(),
			    T(L"启动失败", L"Launch Failed"), MB_ICONERROR | MB_OK);
		return;
	}

	g_app.status_text = T(L"正在启动 OBS Studio...", L"Launching OBS Studio...");
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
	for (int i = 0; i < 15; ++i) {
		if (is_process_running(L"obs64.exe"))
			break;
		Sleep(100);
	}
	refresh_environment_state();
	g_app.status_text = g_app.obs_running
				    ? T(L"已启动 OBS Studio！", L"OBS Studio launched!")
				    : T(L"已发送启动命令，请稍候 OBS 窗口打开。", L"Launch requested. OBS Studio is starting...");
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void cleanup_legacy_pre_rename_install()
{
	std::error_code ec;
	fs::path legacy_root = get_obs_plugins_base() / L"obs-vtuber-fx";
	if (fs::exists(legacy_root, ec)) {
		fs::path old_dll = legacy_root / L"bin" / L"64bit" / L"obs-vtuber-fx.dll";
		if (fs::exists(old_dll, ec)) {
			if (!DeleteFileW(old_dll.c_str())) {
				fs::path backup = old_dll;
				backup += L".old";
				MoveFileExW(old_dll.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING);
				MoveFileExW(backup.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
			}
		}
		fs::remove_all(legacy_root, ec);
	}
	RegDeleteKeyW(HKEY_LOCAL_MACHINE, kLegacyUninstallRegPath);
}

bool write_bytes_safely(const fs::path &dst, const void *data, DWORD size, std::wstring &err_out)
{
	std::error_code ec;
	fs::create_directories(dst.parent_path(), ec);

	auto try_write = [&]() -> bool {
		HANDLE h = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
				       nullptr);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		DWORD written = 0;
		BOOL ok = WriteFile(h, data, size, &written, nullptr);
		CloseHandle(h);
		return ok && written == size;
	};

	if (try_write())
		return true;

	// If OBS is holding rabbitfx.dll open, move the locked file aside cleanly
	DWORD gle = GetLastError();
	if (gle == ERROR_SHARING_VIOLATION || gle == ERROR_ACCESS_DENIED) {
		fs::path backup = dst;
		backup += L".old";
		MoveFileExW(dst.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING);
		MoveFileExW(backup.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
		if (try_write())
			return true;
		gle = GetLastError();
	}

	err_out = std::wstring(T(L"无法写入文件：", L"Failed to write file: ")) + dst.wstring() +
		  T(L"（错误码 ", L" (error ") + std::to_wstring(gle) + T(L"）", L")");
	return false;
}

bool extract_payload_to(const fs::path &target_root, std::wstring &err_out, bool update_ui)
{
	std::error_code ec;
	fs::create_directories(target_root / L"bin" / L"64bit", ec);
	fs::create_directories(target_root / L"data" / L"presets", ec);

	// Clean any old unlocked .old backups
	if (fs::exists(target_root / L"bin" / L"64bit", ec)) {
		for (auto &entry : fs::directory_iterator(target_root / L"bin" / L"64bit", ec)) {
			if (entry.path().extension() == L".old") {
				fs::remove(entry.path(), ec);
			}
		}
	}

	const size_t total = kPayloadCount;
	for (size_t i = 0; i < total; ++i) {
		const PayloadItem &item = kPayloadItems[i];
		HRSRC hRes = FindResourceW(g_app.hinst, MAKEINTRESOURCEW(item.res_id), RT_RCDATA);
		if (!hRes) {
			err_out = std::wstring(T(L"安装包资源损坏（缺少资源 ID ", L"Corrupt installer payload (missing resource ID ")) +
				  std::to_wstring(item.res_id) + T(L"）。", L").");
			return false;
		}
		HGLOBAL hMem = LoadResource(g_app.hinst, hRes);
		DWORD sz = SizeofResource(g_app.hinst, hRes);
		const void *ptr = hMem ? LockResource(hMem) : nullptr;
		if (!ptr || sz == 0) {
			err_out = T(L"读取安装包内置资源失败。", L"Failed to read embedded installer resource.");
			return false;
		}

		fs::path dst = target_root / item.rel_path;
		if (!write_bytes_safely(dst, ptr, sz, err_out)) {
			return false;
		}

		if (update_ui && g_app.hwnd) {
			g_app.progress = static_cast<int>(((i + 1) * 85) / std::max<size_t>(total, 1));
			g_app.status_text = std::wstring(T(L"正在部署：", L"Deploying: ")) + item.rel_path;
			InvalidateRect(g_app.hwnd, nullptr, FALSE);
			UpdateWindow(g_app.hwnd);
		}
	}
	return true;
}

void register_windows_uninstaller(const fs::path &target_root)
{
	wchar_t self_path[MAX_PATH] = {};
	DWORD n = GetModuleFileNameW(nullptr, self_path, MAX_PATH);
	fs::path uninst_exe = target_root / L"uninstall.exe";
	if (n > 0 && n < MAX_PATH) {
		std::error_code ec;
		if (fs::weakly_canonical(self_path, ec) != fs::weakly_canonical(uninst_exe, ec)) {
			CopyFileW(self_path, uninst_exe.c_str(), FALSE);
		}
	}

	HKEY hKey = nullptr;
	if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kUninstallRegPath, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE,
			    nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
		auto set_str = [&](const wchar_t *name, const std::wstring &val) {
			RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(val.c_str()),
				       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
		};
		auto set_dword = [&](const wchar_t *name, DWORD val) {
			RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&val), sizeof(DWORD));
		};

		set_str(L"DisplayName", T(L"RabbitFX（适用于 OBS Studio 的动画摄影场景滤镜）",
					  L"RabbitFX (Anime Photography Scene Filter for OBS Studio)"));
		set_str(L"DisplayVersion", kPayloadVersion);
		set_str(L"Publisher", L"againstlethe (RabbitFX)");
		set_str(L"URLInfoAbout", L"https://github.com/againstlethe/RabbitFX");
		set_str(L"InstallLocation", target_root.wstring());
		set_str(L"UninstallString", L"\"" + uninst_exe.wstring() + L"\" --uninstall");
		set_str(L"DisplayIcon", uninst_exe.wstring());
		set_dword(L"NoModify", 1);
		set_dword(L"NoRepair", 1);
		set_dword(L"EstimatedSize", 700);
		RegCloseKey(hKey);
	}
}

void unregister_windows_uninstaller()
{
	RegDeleteKeyW(HKEY_LOCAL_MACHINE, kUninstallRegPath);
}

void schedule_self_cleanup_if_inside(const fs::path &target_root)
{
	wchar_t self_path[MAX_PATH] = {};
	if (!GetModuleFileNameW(nullptr, self_path, MAX_PATH))
		return;
	std::error_code ec;
	fs::path sp = fs::weakly_canonical(self_path, ec);
	fs::path tr = fs::weakly_canonical(target_root, ec);
	if (sp.wstring().rfind(tr.wstring(), 0) == 0) {
		std::wstring cmd = L"cmd.exe /C ping 127.0.0.1 -n 2 >nul & del /f /q \"" + sp.wstring() +
				   L"\" & rmdir /s /q \"" + tr.wstring() + L"\"";
		STARTUPINFOW si{};
		si.cb = sizeof(si);
		PROCESS_INFORMATION pi{};
		std::vector<wchar_t> buf(cmd.begin(), cmd.end());
		buf.push_back(L'\0');
		if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
				   &si, &pi)) {
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
		}
	}
}

bool perform_uninstall(const fs::path &target_root, std::wstring &err_out)
{
	std::error_code ec;
	fs::path dll = target_root / L"bin" / L"64bit" / L"rabbitfx.dll";
	if (fs::exists(dll, ec)) {
		if (!DeleteFileW(dll.c_str())) {
			fs::path backup = dll;
			backup += L".old";
			MoveFileExW(dll.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING);
			MoveFileExW(backup.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
		}
	}
	fs::remove_all(target_root / L"data", ec);
	fs::remove_all(target_root / L"bin", ec);
	fs::remove(target_root / L"LICENSE", ec);
	fs::remove(target_root / L"NOTICE.md", ec);
	unregister_windows_uninstaller();

	// Try removing root if not running from inside it
	fs::remove(target_root, ec);
	schedule_self_cleanup_if_inside(target_root);
	(void)err_out;
	return true;
}

void do_install_action()
{
	if (g_app.busy)
		return;
	if (g_app.install_done) {
		DestroyWindow(g_app.hwnd);
		return;
	}

	g_app.busy = true;
	g_app.progress = 10;
	g_app.status_text = T(L"正在准备安装目录并清理旧版残留...", L"Preparing install folder & cleaning legacy files...");
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
	UpdateWindow(g_app.hwnd);

	cleanup_legacy_pre_rename_install();
	refresh_environment_state();

	std::wstring err;
	if (!extract_payload_to(g_app.install_root, err, true)) {
		g_app.busy = false;
		g_app.progress = 0;
		g_app.status_text = T(L"安装失败，请查看提示。", L"Installation failed. See error message.");
		InvalidateRect(g_app.hwnd, nullptr, FALSE);
		MessageBoxW(g_app.hwnd, err.c_str(), T(L"RabbitFX 安装失败", L"RabbitFX Setup Failed"), MB_ICONERROR | MB_OK);
		return;
	}

	g_app.progress = 95;
	g_app.status_text = T(L"正在注册卸载项并写入语言首选项...", L"Registering uninstaller & saving language preference...");
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
	UpdateWindow(g_app.hwnd);

	register_windows_uninstaller(g_app.install_root);
	save_ui_language_pref(g_app.lang_en);

	refresh_environment_state();
	g_app.busy = false;
	g_app.install_done = true;
	g_app.uninstall_done = false;
	g_app.progress = 100;
	set_default_idle_status();
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

void do_uninstall_action()
{
	if (g_app.busy)
		return;
	int ans = MessageBoxW(
		g_app.hwnd,
		T(L"确定要从 OBS Studio 中卸载 RabbitFX 插件吗？\n（你保存在用户目录的自定义预设与已导入预设包不会被删除。）",
		  L"Uninstall the RabbitFX plugin from OBS Studio?\n(Your custom & imported presets in AppData will be preserved.)"),
		T(L"确认卸载 RabbitFX", L"Uninstall RabbitFX"), MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2);
	if (ans != IDYES)
		return;

	g_app.busy = true;
	std::wstring err;
	perform_uninstall(g_app.install_root, err);
	refresh_environment_state();
	g_app.busy = false;
	g_app.install_done = false;
	g_app.uninstall_done = true;
	g_app.progress = 0;
	set_default_idle_status();
	InvalidateRect(g_app.hwnd, nullptr, FALSE);
}

// =============================================================================
// GDI Drawing Helpers (Crisp Dark Obsidian Studio Aesthetic)
// =============================================================================

void fill_round_rect(HDC hdc, const RECT &rc, int radius, COLORREF fill, COLORREF border, int border_w = 1)
{
	HBRUSH br = CreateSolidBrush(fill);
	HPEN pen = border_w > 0 ? CreatePen(PS_SOLID, border_w, border) : CreatePen(PS_NULL, 0, 0);
	HGDIOBJ old_br = SelectObject(hdc, br);
	HGDIOBJ old_pen = SelectObject(hdc, pen);
	RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
	SelectObject(hdc, old_br);
	SelectObject(hdc, old_pen);
	DeleteObject(br);
	DeleteObject(pen);
}

bool is_font_installed(const wchar_t *face)
{
	HDC hdc = GetDC(nullptr);
	if (!hdc)
		return false;
	LOGFONTW lf = {};
	lf.lfCharSet = DEFAULT_CHARSET;
	wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
	bool found = false;
	EnumFontFamiliesExW(
		hdc, &lf,
		[](const LOGFONTW *, const TEXTMETRICW *, DWORD, LPARAM lp) -> int {
			*reinterpret_cast<bool *>(lp) = true;
			return 0;
		},
		reinterpret_cast<LPARAM>(&found), 0);
	ReleaseDC(nullptr, hdc);
	return found;
}

HFONT make_font(int pt, int weight = FW_NORMAL)
{
	static const wchar_t *kUiFace = is_font_installed(L"MiSans") ? L"MiSans" : L"Microsoft YaHei UI";
	return CreateFontW(-MulDiv(pt, static_cast<int>(g_app.dpi), 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
			   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
			   DEFAULT_PITCH | FF_SWISS, kUiFace);
}

void draw_text(HDC hdc, const std::wstring &txt, RECT rc, COLORREF col, HFONT fnt, UINT fmt)
{
	HGDIOBJ old_f = SelectObject(hdc, fnt);
	SetTextColor(hdc, col);
	SetBkMode(hdc, TRANSPARENT);
	DrawTextW(hdc, txt.c_str(), static_cast<int>(txt.size()), &rc, fmt);
	SelectObject(hdc, old_f);
}

void compute_button_rects(int cw, int ch)
{
	const int pad = sc(22);
	const int btn_h = sc(38);
	const int footer_h = sc(26);
	const int y = ch - pad - footer_h - btn_h;
	const int gap = sc(10);

	const int close_w = sc(86);
	const int uninst_w = g_app.already_installed ? sc(104) : 0;
	const int right_block = close_w + (uninst_w > 0 ? (uninst_w + gap) : 0);
	const int prim_w = cw - pad * 2 - right_block - gap;

	g_app.rc_primary = {pad, y, pad + prim_w, y + btn_h};
	if (uninst_w > 0) {
		g_app.rc_uninstall = {g_app.rc_primary.right + gap, y, g_app.rc_primary.right + gap + uninst_w,
				      y + btn_h};
		g_app.rc_close = {g_app.rc_uninstall.right + gap, y, cw - pad, y + btn_h};
	} else {
		g_app.rc_uninstall = {0, 0, 0, 0};
		g_app.rc_close = {g_app.rc_primary.right + gap, y, cw - pad, y + btn_h};
	}

	// Language toggle pill in top-right header next to version badge
	const int ver_w = sc(64);
	const int lang_w = sc(46);
	g_app.rc_lang = {cw - pad - ver_w - sc(6) - lang_w, sc(22), cw - pad - ver_w - sc(6), sc(44)};

	// Quick OBS control buttons in top-right of Card 1 (Close OBS / Launch OBS)
	const int c1_right = cw - pad - sc(14);
	const int ob_y = sc(78) + sc(10);
	const int ob_h = sc(24);
	const int ob_w = sc(g_app.lang_en ? 86 : 74);
	const int ob_gap = sc(6);
	g_app.rc_launch_obs = {c1_right - ob_w, ob_y, c1_right, ob_y + ob_h};
	g_app.rc_close_obs = {g_app.rc_launch_obs.left - ob_gap - ob_w, ob_y, g_app.rc_launch_obs.left - ob_gap,
			      ob_y + ob_h};
}

ButtonId hit_test(POINT pt)
{
	if (PtInRect(&g_app.rc_lang, pt))
		return ButtonId::ToggleLang;
	if (PtInRect(&g_app.rc_close_obs, pt))
		return ButtonId::CloseObs;
	if (PtInRect(&g_app.rc_launch_obs, pt))
		return ButtonId::LaunchObs;
	if (PtInRect(&g_app.rc_primary, pt))
		return ButtonId::Primary;
	if (g_app.already_installed && PtInRect(&g_app.rc_uninstall, pt))
		return ButtonId::Uninstall;
	if (PtInRect(&g_app.rc_close, pt))
		return ButtonId::Close;
	return ButtonId::None;
}

void paint_window(HWND hwnd)
{
	PAINTSTRUCT ps;
	HDC hdc_screen = BeginPaint(hwnd, &ps);

	RECT rc_client{};
	GetClientRect(hwnd, &rc_client);
	const int cw = rc_client.right - rc_client.left;
	const int ch = rc_client.bottom - rc_client.top;
	compute_button_rects(cw, ch);

	// Double-buffer for flicker-free rendering
	HDC hdc = CreateCompatibleDC(hdc_screen);
	HBITMAP hbm = CreateCompatibleBitmap(hdc_screen, cw, ch);
	HGDIOBJ old_bm = SelectObject(hdc, hbm);

	// Background
	HBRUSH bg_br = CreateSolidBrush(kColBg);
	FillRect(hdc, &rc_client, bg_br);
	DeleteObject(bg_br);

	// Top gradient-like accent bar (2-segment indigo -> sky cyan)
	RECT bar_l = {0, 0, cw / 2, sc(3)};
	RECT bar_r = {cw / 2, 0, cw, sc(3)};
	HBRUSH br_a = CreateSolidBrush(kColAccentA);
	HBRUSH br_b = CreateSolidBrush(kColAccentB);
	FillRect(hdc, &bar_l, br_a);
	FillRect(hdc, &bar_r, br_b);
	DeleteObject(br_a);
	DeleteObject(br_b);

	HFONT f_title = make_font(16, FW_BOLD);
	HFONT f_sub = make_font(9, FW_NORMAL);
	HFONT f_badge = make_font(8, FW_BOLD);
	HFONT f_head = make_font(10, FW_BOLD);
	HFONT f_body = make_font(9, FW_NORMAL);
	HFONT f_btn = make_font(10, FW_BOLD);
	HFONT f_foot = make_font(8, FW_NORMAL);

	const int pad = sc(22);

	// --- Title Banner with Custom App Icon ---
	int text_x = pad;
	if (g_app.logo_icon) {
		int icon_sz = sc(44);
		DrawIconEx(hdc, pad, sc(20), g_app.logo_icon, icon_sz, icon_sz, 0, nullptr, DI_NORMAL);
		text_x = pad + icon_sz + sc(12);
	}

	RECT rc_title = {text_x, sc(18), g_app.rc_lang.left - sc(8), sc(46)};
	draw_text(hdc, L"RabbitFX", rc_title, kColTextMain, f_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

	// Language switcher pill (中文 / EN)
	COLORREF lg_bg = (g_app.hovered == ButtonId::ToggleLang) ? RGB(34, 49, 76) : RGB(24, 31, 48);
	COLORREF lg_bd = (g_app.hovered == ButtonId::ToggleLang) ? kColAccentB : RGB(52, 65, 92);
	fill_round_rect(hdc, g_app.rc_lang, sc(11), lg_bg, lg_bd, 1);
	draw_text(hdc, g_app.lang_en ? L"中文" : L"EN", g_app.rc_lang, RGB(186, 230, 253), f_badge,
		  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	// Version badge pill
	RECT rc_ver = {cw - pad - sc(64), sc(22), cw - pad, sc(44)};
	fill_round_rect(hdc, rc_ver, sc(11), RGB(26, 37, 64), kColAccentB, 1);
	draw_text(hdc, std::wstring(L"v") + kPayloadVersion, rc_ver, RGB(125, 211, 252), f_badge,
		  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	RECT rc_sub = {text_x, sc(46), cw - pad, sc(66)};
	draw_text(hdc,
		  T(L"适用于 OBS Studio 的原生动画摄影滤镜 · 零 Spout2 独立运行 (Windows x64)",
		    L"Native Anime Photography Scene Filter for OBS Studio · Zero Spout2 (Windows x64)"),
		  rc_sub, kColTextSub, f_sub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

	// --- Status & Target Info Card ---
	RECT rc_card1 = {pad, sc(78), cw - pad, sc(208)};
	fill_round_rect(hdc, rc_card1, sc(12), kColCard, kColCardBorder, 1);

	// Left vertical indicator
	RECT dot1 = {rc_card1.left + sc(14), rc_card1.top + sc(15), rc_card1.left + sc(18), rc_card1.top + sc(31)};
	fill_round_rect(hdc, dot1, sc(2), kColAccentB, kColAccentB, 0);
	draw_text(hdc, T(L"安装环境与目标目录", L"Environment & Install Target"),
		  {dot1.right + sc(8), rc_card1.top + sc(12), g_app.rc_close_obs.left - sc(8), rc_card1.top + sc(34)},
		  kColTextMain, f_head, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

	// Top-right OBS control buttons: [Close OBS] [Launch OBS]
	{
		COLORREF co_bg = g_app.obs_running
					 ? (g_app.hovered == ButtonId::CloseObs ? RGB(108, 42, 54) : RGB(78, 30, 40))
					 : (g_app.hovered == ButtonId::CloseObs ? RGB(34, 41, 56) : RGB(26, 31, 44));
		COLORREF co_bd = g_app.obs_running ? RGB(180, 68, 84) : kColCardBorder;
		COLORREF co_tx = g_app.obs_running ? RGB(254, 202, 202) : kColTextMuted;
		fill_round_rect(hdc, g_app.rc_close_obs, sc(6), co_bg, co_bd, 1);
		draw_text(hdc, T(L"关闭 OBS", L"Close OBS"), g_app.rc_close_obs, co_tx, f_badge,
			  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

		COLORREF lo_bg = !g_app.obs_running
					 ? (g_app.hovered == ButtonId::LaunchObs ? RGB(22, 112, 150) : RGB(18, 86, 118))
					 : (g_app.hovered == ButtonId::LaunchObs ? RGB(36, 46, 66) : RGB(28, 35, 50));
		COLORREF lo_bd = !g_app.obs_running ? kColAccentB : kColCardBorder;
		COLORREF lo_tx = !g_app.obs_running ? RGB(224, 242, 254) : kColTextSub;
		fill_round_rect(hdc, g_app.rc_launch_obs, sc(6), lo_bg, lo_bd, 1);
		draw_text(hdc, T(L"启动 OBS", L"Launch OBS"), g_app.rc_launch_obs, lo_tx, f_badge,
			  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	}

	// Status pills inside card 1
	RECT pill1 = {rc_card1.left + sc(14), rc_card1.top + sc(42), rc_card1.left + sc(g_app.lang_en ? 202 : 172),
		      rc_card1.top + sc(64)};
	fill_round_rect(hdc, pill1, sc(10), g_app.already_installed ? kColOkBg : RGB(30, 38, 56),
			g_app.already_installed ? kColOkText : kColCardBorder, 1);
	draw_text(hdc,
		  g_app.already_installed ? T(L"状态：已安装（可覆盖更新）", L"Status: Installed (Update)")
					  : T(L"状态：全新安装", L"Status: Fresh Install"),
		  pill1, g_app.already_installed ? kColOkText : kColTextMain, f_badge,
		  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	RECT pill2 = {pill1.right + sc(8), rc_card1.top + sc(42), rc_card1.right - sc(14), rc_card1.top + sc(64)};
	fill_round_rect(hdc, pill2, sc(10), g_app.obs_running ? kColWarnBg : kColOkBg,
			g_app.obs_running ? kColWarnText : kColOkText, 1);
	draw_text(hdc,
		  g_app.obs_running ? T(L"OBS 正在运行（安装后重启生效）", L"OBS Running (Restart after install)")
				    : T(L"OBS 未运行（可直接安全写入）", L"OBS Closed (Ready to install)"),
		  pill2, g_app.obs_running ? kColWarnText : kColOkText, f_badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	draw_text(hdc, std::wstring(T(L"安装路径：", L"Target: ")) + g_app.install_root.wstring(),
		  {rc_card1.left + sc(14), rc_card1.top + sc(74), rc_card1.right - sc(14), rc_card1.top + sc(96)},
		  RGB(203, 213, 225), f_body, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

	std::wstring contents_desc;
	if (kPayloadPresetCount > 0) {
		contents_desc = g_app.lang_en
					? (L"Includes: rabbitfx.dll + 6 D3D11 shaders + " +
					   std::to_wstring(kPayloadPresetCount) + L" presets + Bilingual Dock + GPL")
					: (L"安装内容：rabbitfx.dll + 6 个着色器 + " +
					   std::to_wstring(kPayloadPresetCount) + L" 款精选预设 + 中英双语工作台 + GPL 协议");
	} else {
		contents_desc = T(L"安装内容：rabbitfx.dll + 6 个着色器 + 中英双语工作台（开源基础版）+ GPL 协议",
				  L"Includes: rabbitfx.dll + 6 D3D11 shaders + Bilingual Workbench (Open Source) + GPL");
	}

	draw_text(hdc, contents_desc,
		  {rc_card1.left + sc(14), rc_card1.top + sc(98), rc_card1.right - sc(14), rc_card1.top + sc(120)},
		  kColTextSub, f_body, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

	// --- Quick Usage Guide Card ---
	RECT rc_card2 = {pad, sc(220), cw - pad, sc(304)};
	fill_round_rect(hdc, rc_card2, sc(12), kColCard, kColCardBorder, 1);
	draw_text(hdc, T(L"安装后 2 步快速上手", L"Quick Start (2 Steps After Install)"),
		  {rc_card2.left + sc(14), rc_card2.top + sc(10), rc_card2.right - sc(14), rc_card2.top + sc(30)},
		  RGB(125, 211, 252), f_head, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
	draw_text(hdc,
		  T(L"1. 在 OBS 中右键目标「场景」→「滤镜」→ 添加「RabbitFX（动画摄影滤镜）」\n"
		    L"2. 顶部菜单「停靠窗口」→ 打开「RabbitFX 摄影工作台」即可一键智能打光、吸色与切换预设",
		    L"1. In OBS Studio, right-click your Scene -> Filters -> Add 'RabbitFX (Anime Photography Filter)'\n"
		    L"2. Open Docks -> 'RabbitFX Workbench' for 1-click Auto-Match, Eyedropper & Cloud Scene Presets"),
		  {rc_card2.left + sc(14), rc_card2.top + sc(34), rc_card2.right - sc(14), rc_card2.bottom - sc(8)},
		  kColTextSub, f_body, DT_LEFT | DT_WORDBREAK);

	// --- Progress Bar + Status Line ---
	RECT rc_prog_bg = {pad, sc(316), cw - pad, sc(324)};
	fill_round_rect(hdc, rc_prog_bg, sc(4), RGB(31, 38, 54), RGB(44, 53, 74), 1);
	if (g_app.progress > 0) {
		int pw = MulDiv(rc_prog_bg.right - rc_prog_bg.left, std::clamp(g_app.progress, 0, 100), 100);
		RECT rc_prog_fg = {rc_prog_bg.left, rc_prog_bg.top, rc_prog_bg.left + std::max(pw, sc(8)),
				   rc_prog_bg.bottom};
		fill_round_rect(hdc, rc_prog_fg, sc(4), g_app.install_done ? kColOkText : kColAccentB,
				g_app.install_done ? kColOkText : kColAccentB, 0);
	}

	RECT rc_stat = {pad, sc(330), cw - pad, sc(350)};
	draw_text(hdc, g_app.status_text, rc_stat, g_app.install_done ? kColOkText : RGB(203, 213, 225), f_body,
		  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

	// --- Buttons ---
	COLORREF prim_bg = g_app.install_done ? RGB(16, 145, 102)
					      : (g_app.hovered == ButtonId::Primary ? kColAccentHover : kColAccentA);
	fill_round_rect(hdc, g_app.rc_primary, sc(8), prim_bg, prim_bg, 0);
	std::wstring prim_lbl = g_app.install_done
					? T(L"完成并关闭", L"Finish & Close")
					: (g_app.already_installed ? T(L"一键更新安装", L"Update RabbitFX")
								   : T(L"一键安装到 OBS", L"Install to OBS"));
	draw_text(hdc, prim_lbl, g_app.rc_primary, RGB(255, 255, 255), f_btn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	if (g_app.already_installed) {
		COLORREF ubg = (g_app.hovered == ButtonId::Uninstall) ? kColBtnDangerHover : kColBtnDanger;
		fill_round_rect(hdc, g_app.rc_uninstall, sc(8), ubg, RGB(153, 54, 68), 1);
		draw_text(hdc, T(L"卸载插件", L"Uninstall"), g_app.rc_uninstall, RGB(254, 202, 202), f_btn,
			  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	}

	COLORREF cbg = (g_app.hovered == ButtonId::Close) ? kColBtnSecHover : kColBtnSec;
	fill_round_rect(hdc, g_app.rc_close, sc(8), cbg, kColCardBorder, 1);
	draw_text(hdc, T(L"退出", L"Exit"), g_app.rc_close, kColTextMain, f_btn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

	// --- Open-Source GPL & Trademark Compliance Footer ---
	RECT rc_foot = {pad, ch - pad - sc(18), cw - pad, ch - sc(6)};
	draw_text(hdc,
		  T(L"插件本体 GPLv2+/GPLv3 开源 · github.com/againstlethe/RabbitFX · 与 OBS Project 无官方关联",
		    L"Open-Source GPLv2+/GPLv3 · github.com/againstlethe/RabbitFX · Not affiliated with OBS Project"),
		  rc_foot, kColTextMuted, f_foot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

	DeleteObject(f_title);
	DeleteObject(f_sub);
	DeleteObject(f_badge);
	DeleteObject(f_head);
	DeleteObject(f_body);
	DeleteObject(f_btn);
	DeleteObject(f_foot);

	BitBlt(hdc_screen, 0, 0, cw, ch, hdc, 0, 0, SRCCOPY);
	SelectObject(hdc, old_bm);
	DeleteObject(hbm);
	DeleteDC(hdc);
	EndPaint(hwnd, &ps);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg) {
	case WM_CREATE: {
		g_app.hwnd = hwnd;
		g_app.dpi = GetDpiForWindow(hwnd);
		BOOL dark = TRUE;
		if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark)))) {
			DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
		}
		SetTimer(hwnd, 1, 1200, nullptr);
		return 0;
	}
	case WM_TIMER: {
		if (wp == 1 && !g_app.busy) {
			bool prev = g_app.obs_running;
			refresh_environment_state();
			if (g_app.obs_running != prev) {
				InvalidateRect(hwnd, nullptr, FALSE);
			}
		}
		return 0;
	}
	case WM_DPICHANGED: {
		g_app.dpi = HIWORD(wp);
		const RECT *suggested = reinterpret_cast<const RECT *>(lp);
		SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
			     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;
	}
	case WM_MOUSEMOVE: {
		POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
		ButtonId hit = hit_test(pt);
		if (hit != g_app.hovered) {
			g_app.hovered = hit;
			InvalidateRect(hwnd, nullptr, FALSE);
		}
		if (!g_app.tracking_mouse) {
			TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
			TrackMouseEvent(&tme);
			g_app.tracking_mouse = true;
		}
		return 0;
	}
	case WM_MOUSELEAVE: {
		g_app.tracking_mouse = false;
		if (g_app.hovered != ButtonId::None) {
			g_app.hovered = ButtonId::None;
			InvalidateRect(hwnd, nullptr, FALSE);
		}
		return 0;
	}
	case WM_SETCURSOR: {
		if (LOWORD(lp) == HTCLIENT) {
			POINT pt{};
			GetCursorPos(&pt);
			ScreenToClient(hwnd, &pt);
			SetCursor(LoadCursorW(nullptr, hit_test(pt) != ButtonId::None ? IDC_HAND : IDC_ARROW));
			return TRUE;
		}
		break;
	}
	case WM_LBUTTONUP: {
		POINT pt = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
		switch (hit_test(pt)) {
		case ButtonId::ToggleLang:
			if (!g_app.busy) {
				g_app.lang_en = !g_app.lang_en;
				set_default_idle_status();
				SetWindowTextW(hwnd, make_window_title().c_str());
				InvalidateRect(hwnd, nullptr, FALSE);
			}
			break;
		case ButtonId::CloseObs:
			do_close_obs_action();
			break;
		case ButtonId::LaunchObs:
			do_launch_obs_action();
			break;
		case ButtonId::Primary:
			do_install_action();
			break;
		case ButtonId::Uninstall:
			do_uninstall_action();
			break;
		case ButtonId::Close:
			DestroyWindow(hwnd);
			break;
		case ButtonId::None:
			break;
		}
		return 0;
	}
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		paint_window(hwnd);
		return 0;
	case WM_DESTROY:
		KillTimer(hwnd, 1);
		if (g_app.logo_icon) {
			DestroyIcon(g_app.logo_icon);
			g_app.logo_icon = nullptr;
		}
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow)
{
	g_app.hinst = hInstance;
	g_app.lang_en = detect_default_lang_en();
	refresh_environment_state();

	int argc = 0;
	LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	bool cli_silent = false;
	bool cli_uninstall = false;
	fs::path cli_extract_dir;

	for (int i = 1; i < argc; ++i) {
		if (_wcsicmp(argv[i], L"/S") == 0 || _wcsicmp(argv[i], L"--silent") == 0) {
			cli_silent = true;
		} else if (_wcsicmp(argv[i], L"--uninstall") == 0) {
			cli_uninstall = true;
		} else if (_wcsicmp(argv[i], L"--extract-to") == 0 && i + 1 < argc) {
			cli_extract_dir = argv[++i];
		} else if (_wcsicmp(argv[i], L"--lang") == 0 && i + 1 < argc) {
			const wchar_t *lv = argv[++i];
			if (_wcsnicmp(lv, L"en", 2) == 0)
				g_app.lang_en = true;
			else if (_wcsnicmp(lv, L"zh", 2) == 0)
				g_app.lang_en = false;
		}
	}
	if (argv)
		LocalFree(argv);

	set_default_idle_status();

	// Verification / portable extraction CLI mode
	if (!cli_extract_dir.empty()) {
		std::wstring err;
		return extract_payload_to(cli_extract_dir, err, false) ? 0 : 1;
	}

	if (cli_uninstall) {
		if (!cli_silent) {
			int ans = MessageBoxW(
				nullptr,
				T(L"确定要从 OBS Studio 中卸载 RabbitFX 插件吗？\n（你保存的自定义预设与已导入预设包会保留。）",
				  L"Uninstall RabbitFX from OBS Studio?\n(Your custom & imported presets in AppData will be preserved.)"),
				T(L"卸载 RabbitFX", L"Uninstall RabbitFX"), MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2);
			if (ans != IDYES)
				return 0;
		}
		std::wstring err;
		perform_uninstall(g_app.install_root, err);
		if (!cli_silent) {
			MessageBoxW(nullptr,
				    T(L"已卸载 RabbitFX 插件。若 OBS 正在运行，请重启 OBS 完成清理。",
				      L"RabbitFX has been uninstalled. Restart OBS Studio if it is currently running."),
				    T(L"卸载完成", L"Uninstall Complete"), MB_ICONINFORMATION | MB_OK);
		}
		return 0;
	}

	if (cli_silent) {
		cleanup_legacy_pre_rename_install();
		std::wstring err;
		if (!extract_payload_to(g_app.install_root, err, false))
			return 1;
		register_windows_uninstaller(g_app.install_root);
		save_ui_language_pref(g_app.lang_en);
		return 0;
	}

	HICON hIconBig = static_cast<HICON>(
		LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
			   GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
	HICON hIconSm = static_cast<HICON>(
		LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
			   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

	WNDCLASSEXW wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hIcon = hIconBig ? hIconBig : LoadIconW(nullptr, IDI_APPLICATION);
	wc.hIconSm = hIconSm ? hIconSm : wc.hIcon;
	wc.lpszClassName = kWndClass;
	RegisterClassExW(&wc);

	HDC scr_dc = GetDC(nullptr);
	g_app.dpi = static_cast<UINT>(GetDeviceCaps(scr_dc, LOGPIXELSX));
	ReleaseDC(nullptr, scr_dc);

	g_app.logo_icon = static_cast<HICON>(
		LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, sc(44), sc(44), LR_DEFAULTCOLOR));

	DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
	RECT wr = {0, 0, sc(kBaseW), sc(kBaseH)};
	AdjustWindowRectExForDpi(&wr, style, FALSE, 0, g_app.dpi);
	int ww = wr.right - wr.left;
	int wh = wr.bottom - wr.top;
	int sx = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
	int sy = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;

	HWND hwnd = CreateWindowExW(0, kWndClass, make_window_title().c_str(), style, sx, sy, ww, wh, nullptr, nullptr,
				    hInstance, nullptr);
	if (!hwnd)
		return 1;

	ShowWindow(hwnd, nCmdShow);
	UpdateWindow(hwnd);

	MSG msg{};
	while (GetMessageW(&msg, nullptr, 0, 0)) {
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	return 0;
}
