#include "AppContainerWin.h"
#include <spdlog/spdlog.h>
#include <wil/resource.h>
#include <wil/win32_helpers.h>
#include <userenv.h>
#include <sddl.h>
#include <aclapi.h>
#include <filesystem>

#pragma comment(lib, "userenv.lib")

namespace ghost::isolation {

namespace {

std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int size = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return "";
    std::string str(size - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &str[0], size, nullptr, nullptr);
    return str;
}

std::wstring ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int size = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), nullptr, 0);
    std::wstring result(size, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), &result[0], size);
    return result;
}

bool GrantReadExecuteToFolder(const std::wstring& folder_path, PSID app_container_sid) {
    std::wstring folder_path_copy = folder_path;
    PACL old_dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    DWORD get_res = GetNamedSecurityInfoW(
        folder_path_copy.data(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION,
        nullptr, nullptr,
        &old_dacl, nullptr,
        &sd
    );
    auto sd_cleanup = wil::scope_exit([&]() { if (sd) LocalFree(sd); });
    if (get_res != ERROR_SUCCESS) {
        spdlog::error("GetNamedSecurityInfoW for folder {} failed: {}", WideToUtf8(folder_path), get_res);
        return false;
    }

    PSID app_package_sid = nullptr;
    PSID restricted_app_package_sid = nullptr;

    if (!ConvertStringSidToSidW(L"S-1-15-2-1", &app_package_sid)) {
        spdlog::error("ConvertStringSidToSidW S-1-15-2-1 failed");
        return false;
    }
    auto sid1_cleanup = wil::scope_exit([&]() { LocalFree(app_package_sid); });

    if (!ConvertStringSidToSidW(L"S-1-15-2-2", &restricted_app_package_sid)) {
        spdlog::error("ConvertStringSidToSidW S-1-15-2-2 failed");
        return false;
    }
    auto sid2_cleanup = wil::scope_exit([&]() { LocalFree(restricted_app_package_sid); });

    EXPLICIT_ACCESSW ea[3]{};

    // Entry 0: specific AppContainer SID
    ea[0].grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
    ea[0].grfAccessMode        = GRANT_ACCESS;
    ea[0].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea[0].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[0].Trustee.TrusteeType  = TRUSTEE_IS_USER;
    ea[0].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(app_container_sid);

    // Entry 1: ALL APPLICATION PACKAGES
    ea[1].grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
    ea[1].grfAccessMode        = GRANT_ACCESS;
    ea[1].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea[1].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[1].Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea[1].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(app_package_sid);

    // Entry 2: ALL RESTRICTED APPLICATION PACKAGES
    ea[2].grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
    ea[2].grfAccessMode        = GRANT_ACCESS;
    ea[2].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea[2].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[2].Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea[2].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(restricted_app_package_sid);

    PACL new_dacl = nullptr;
    DWORD acl_result = SetEntriesInAclW(3, ea, old_dacl, &new_dacl);
    auto acl_cleanup = wil::scope_exit([&]() { if (new_dacl) LocalFree(new_dacl); });
    if (acl_result != ERROR_SUCCESS) {
        spdlog::error("SetEntriesInAclW for folder failed: {}", acl_result);
        return false;
    }

    DWORD set_result = SetNamedSecurityInfoW(
        folder_path_copy.data(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION,
        nullptr, nullptr,
        new_dacl, nullptr
    );
    if (set_result != ERROR_SUCCESS) {
        spdlog::error("SetNamedSecurityInfoW for folder failed: {}", set_result);
        return false;
    }
    return true;
}

} // namespace

AppContainerSpawnResult AppContainerWin::SpawnIsolatedRenderer(
    uint32_t tab_id,
    ipc::SecurityMode mode,
    const std::string& channel_name,
    const ipc::SessionToken& token,
    HWND parent_hwnd)
{
    AppContainerSpawnResult result{};

    // ── Step 1: Build profile name ────────────────────────────────────────────
    wchar_t profile_name_buf[64];
    swprintf_s(profile_name_buf, L"GhostBrowser.Tab.%08X", tab_id);
    std::wstring profile_name(profile_name_buf);

    // ── Step 2: Create the AppContainer profile ───────────────────────────────
    PSID app_container_sid = nullptr;
    HRESULT hr = CreateAppContainerProfile(
        profile_name.c_str(),          // unique name
        L"Ghost Browser Isolated Tab", // display name
        L"Sandboxed renderer for Ghost Browser", // description
        nullptr,                       // capabilities array — ZERO capabilities
        0,                             // capability count — ZERO
        &app_container_sid
    );

    if (FAILED(hr)) {
        if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
            spdlog::warn("AppContainer profile already exists: {} — deriving SID",
                          WideToUtf8(profile_name));
            hr = DeriveAppContainerSidFromAppContainerName(
                profile_name.c_str(), &app_container_sid);
            if (FAILED(hr)) {
                spdlog::error("DeriveAppContainerSidFromAppContainerName failed: {:#010x}", hr);
                return result;
            }
        } else {
            spdlog::error("CreateAppContainerProfile failed: {:#010x}", hr);
            return result;
        }
    }

    auto sid_cleanup = wil::scope_exit([&]() {
        if (app_container_sid) FreeSid(app_container_sid);
    });

    std::wstring udf_path;
    LPWSTR sid_string = nullptr;
    if (ConvertSidToStringSidW(app_container_sid, &sid_string)) {
        spdlog::info("Tab {} AppContainer SID: {}", tab_id, WideToUtf8(sid_string));
        
        PWSTR path_buf = nullptr;
        HRESULT hr_path = GetAppContainerFolderPath(sid_string, &path_buf);
        if (SUCCEEDED(hr_path)) {
            udf_path = std::wstring(path_buf) + L"\\LocalState\\UDF";
            CoTaskMemFree(path_buf);
        } else {
            spdlog::warn("GetAppContainerFolderPath failed: {:#010x}. Falling back to temp.", hr_path);
        }
        LocalFree(sid_string);
    }

    if (udf_path.empty()) {
        wchar_t temp_path[MAX_PATH];
        GetTempPathW(MAX_PATH, temp_path);
        udf_path = std::wstring(temp_path) + L"GhostBrowser-UDF-" + profile_name_buf;
    }

    if (!PrepareUserDataFolder(udf_path, app_container_sid)) {
        spdlog::error("PrepareUserDataFolder failed for tab {}", tab_id);
        return result;
    }

    // ── Step 4: Build SECURITY_CAPABILITIES ──────────────────────────────────
    SECURITY_CAPABILITIES sc{};
    sc.AppContainerSid  = app_container_sid;
    sc.Capabilities     = nullptr;  // Zero capabilities — intentional
    sc.CapabilityCount  = 0;

    // ── Step 5: Build STARTUPINFOEXW with 2 attributes ────────────────────────
    SIZE_T attr_list_size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &attr_list_size);
    auto attr_buf = std::make_unique<uint8_t[]>(attr_list_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attr_list =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.get());

    if (!InitializeProcThreadAttributeList(attr_list, 2, 0, &attr_list_size)) {
        spdlog::error("InitializeProcThreadAttributeList failed: {}", GetLastError());
        return result;
    }
    auto attr_cleanup = wil::scope_exit([&]() {
        DeleteProcThreadAttributeList(attr_list);
    });

    if (!UpdateProcThreadAttribute(attr_list, 0,
            PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
            &sc, sizeof(sc), nullptr, nullptr)) {
        spdlog::error("UpdateProcThreadAttribute (SECURITY_CAPABILITIES) failed: {}",
                       GetLastError());
        return result;
    }

    DWORD64 mitigation_policy = 0;

    if (!UpdateProcThreadAttribute(attr_list, 0,
            PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY,
            &mitigation_policy, sizeof(mitigation_policy),
            nullptr, nullptr)) {
        spdlog::error("UpdateProcThreadAttribute (MITIGATION_POLICY) failed: {}",
                       GetLastError());
        return result;
    }

    // ── Step 6: Build command line ────────────────────────────────────────────
    std::wstring cmd_line = BuildCommandLine(tab_id, mode, channel_name, token, udf_path, parent_hwnd);

    // ── Step 7: Configure STARTUPINFOEXW ─────────────────────────────────────
    STARTUPINFOEXW si_ex{};
    si_ex.StartupInfo.cb         = sizeof(STARTUPINFOEXW);
    si_ex.StartupInfo.dwFlags    = STARTF_UNTRUSTEDSOURCE; // Mark as sandboxed
    si_ex.lpAttributeList        = attr_list;

    // ── Step 8: Get renderer executable path ──────────────────────────────────
    wchar_t exe_path_buf[MAX_PATH];
    GetModuleFileNameW(nullptr, exe_path_buf, MAX_PATH);
    std::filesystem::path exe_dir(exe_path_buf);
    exe_dir = exe_dir.parent_path();
    
    std::vector<std::filesystem::path> search_paths = {
        exe_dir / L"ghost_renderer.exe",
        exe_dir / L"../renderer/Debug/ghost_renderer.exe",
        exe_dir / L"../renderer/Release/ghost_renderer.exe",
        exe_dir / L"../renderer/ghost_renderer.exe",
        exe_dir / L"../../src/renderer/Debug/ghost_renderer.exe",
        exe_dir / L"../../src/renderer/Release/ghost_renderer.exe",
        exe_dir / L"../../src/renderer/ghost_renderer.exe",
        exe_dir / L"../../../src/renderer/Debug/ghost_renderer.exe",
        exe_dir / L"../../../src/renderer/Release/ghost_renderer.exe",
        exe_dir / L"../../../src/renderer/ghost_renderer.exe"
    };

    std::wstring renderer_path = L"ghost_renderer.exe";
    for (const auto& p : search_paths) {
        if (std::filesystem::exists(p)) {
            renderer_path = p.wstring();
            break;
        }
    }

    std::filesystem::path renderer_dir = std::filesystem::path(renderer_path).parent_path();
    if (!renderer_dir.empty()) {
        if (!GrantReadExecuteToFolder(renderer_dir.wstring(), app_container_sid)) {
            spdlog::warn("GrantReadExecuteToFolder failed for {}", WideToUtf8(renderer_dir.wstring()));
        }
    }

    // ── Step 9: CreateProcessW ────────────────────────────────────────────────
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(
        renderer_path.c_str(),     // lpApplicationName
        cmd_line.data(),           // lpCommandLine (mutable)
        nullptr,                   // process SA
        nullptr,                   // thread SA
        FALSE,                     // bInheritHandles — FALSE for AppContainer
        CREATE_SUSPENDED |
        EXTENDED_STARTUPINFO_PRESENT |
        CREATE_NEW_PROCESS_GROUP |
        CREATE_NO_WINDOW,          // no console window
        nullptr,                   // inherit environment
        nullptr,                   // current directory
        &si_ex.StartupInfo,
        &pi
    );

    if (!ok) {
        DWORD err = GetLastError();
        spdlog::error("CreateProcessW for AppContainer renderer failed: "
                       "error={}, path={}", err, WideToUtf8(renderer_path));
        return result;
    }

    // ── Step 10: Resume and return ────────────────────────────────────────────
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    spdlog::info("AppContainer renderer spawned: tab={} pid={} profile={}",
                  tab_id, pi.dwProcessId, WideToUtf8(profile_name));

    result.success        = true;
    result.pid            = pi.dwProcessId;
    result.process_handle = pi.hProcess;
    result.profile_name   = profile_name;
    result.udf_path       = udf_path;
    return result;
}

bool AppContainerWin::PrepareUserDataFolder(
    const std::wstring& udf_path,
    PSID app_container_sid)
{
    std::error_code ec;
    std::filesystem::create_directories(udf_path, ec);
    if (ec) {
        spdlog::error("create_directories failed for UDF {}: {}",
                       WideToUtf8(udf_path), ec.message());
        return false;
    }

    EXPLICIT_ACCESSW ea[3]{};

    // ACE 0: current user
    HANDLE token_handle = INVALID_HANDLE_VALUE;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token_handle)) {
        spdlog::error("PrepareUserDataFolder: OpenProcessToken failed: {}", GetLastError());
        return false;
    }
    auto token_cleanup = wil::scope_exit([&]() { CloseHandle(token_handle); });

    DWORD token_info_size = 0;
    GetTokenInformation(token_handle, TokenUser, nullptr, 0, &token_info_size);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        spdlog::error("PrepareUserDataFolder: GetTokenInformation failed: {}", GetLastError());
        return false;
    }
    auto token_info_buf = std::make_unique<uint8_t[]>(token_info_size);
    if (!GetTokenInformation(token_handle, TokenUser,
                         token_info_buf.get(), token_info_size, &token_info_size)) {
        spdlog::error("PrepareUserDataFolder: GetTokenInformation user failed: {}", GetLastError());
        return false;
    }
    PSID user_sid = reinterpret_cast<TOKEN_USER*>(token_info_buf.get())->User.Sid;

    ea[0].grfAccessPermissions = GENERIC_ALL;
    ea[0].grfAccessMode        = SET_ACCESS;
    ea[0].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea[0].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[0].Trustee.TrusteeType  = TRUSTEE_IS_USER;
    ea[0].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(user_sid);

    // ACE 1: AppContainer SID
    ea[1].grfAccessPermissions = GENERIC_ALL;
    ea[1].grfAccessMode        = SET_ACCESS;
    ea[1].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea[1].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[1].Trustee.TrusteeType  = TRUSTEE_IS_USER;
    ea[1].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(app_container_sid);

    // ACE 2: ALL APPLICATION PACKAGES SID (S-1-15-2-1)
    PSID app_package_sid = nullptr;
    SID_IDENTIFIER_AUTHORITY app_package_authority = SECURITY_APP_PACKAGE_AUTHORITY;
    if (!AllocateAndInitializeSid(
        &app_package_authority,
        2,
        SECURITY_APP_PACKAGE_BASE_RID,
        SECURITY_BUILTIN_PACKAGE_ANY_PACKAGE,
        0, 0, 0, 0, 0, 0,
        &app_package_sid
    )) {
        spdlog::error("PrepareUserDataFolder: AllocateAndInitializeSid S-1-15-2-1 failed: {}", GetLastError());
        return false;
    }
    auto package_sid_cleanup = wil::scope_exit([&]() {
        if (app_package_sid) FreeSid(app_package_sid);
    });

    ea[2].grfAccessPermissions = GENERIC_ALL;
    ea[2].grfAccessMode        = SET_ACCESS;
    ea[2].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea[2].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea[2].Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea[2].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(app_package_sid);

    // ACE 3: ALL RESTRICTED APPLICATION PACKAGES SID (S-1-15-2-2)
    PSID restricted_app_package_sid = nullptr;
    if (!ConvertStringSidToSidW(L"S-1-15-2-2", &restricted_app_package_sid)) {
        spdlog::error("PrepareUserDataFolder: ConvertStringSidToSidW S-1-15-2-2 failed: {}", GetLastError());
        return false;
    }
    auto restricted_sid_cleanup = wil::scope_exit([&]() {
        LocalFree(restricted_app_package_sid);
    });

    EXPLICIT_ACCESSW ea4[4]{};
    ea4[0] = ea[0];
    ea4[1] = ea[1];
    ea4[2] = ea[2];

    ea4[3].grfAccessPermissions = GENERIC_ALL;
    ea4[3].grfAccessMode        = SET_ACCESS;
    ea4[3].grfInheritance       = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    ea4[3].Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea4[3].Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea4[3].Trustee.ptstrName    = reinterpret_cast<LPWSTR>(restricted_app_package_sid);

    PACL new_dacl = nullptr;
    DWORD acl_result = SetEntriesInAclW(4, ea4, nullptr, &new_dacl);
    auto acl_cleanup = wil::scope_exit([&]() {
        if (new_dacl) LocalFree(new_dacl);
    });

    if (acl_result != ERROR_SUCCESS) {
        spdlog::error("SetEntriesInAclW for UDF failed: {}", acl_result);
        return false;
    }

    std::wstring udf_path_copy = udf_path;
    DWORD set_result = SetNamedSecurityInfoW(
        udf_path_copy.data(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        new_dacl,
        nullptr
    );

    if (set_result != ERROR_SUCCESS) {
        spdlog::error("SetNamedSecurityInfoW for UDF failed: {}", set_result);
        return false;
    }

    spdlog::debug("UDF prepared with AppContainer DACL: {}", WideToUtf8(udf_path));
    return true;
}

void AppContainerWin::Cleanup(
    const std::wstring& profile_name,
    const std::wstring& udf_path)
{
    std::error_code ec;
    std::filesystem::remove_all(udf_path, ec);
    if (ec) {
        spdlog::warn("UDF cleanup failed for {}: {}", WideToUtf8(udf_path), ec.message());
    }

    HRESULT hr = DeleteAppContainerProfile(profile_name.c_str());
    if (FAILED(hr)) {
        if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) {
            spdlog::warn("DeleteAppContainerProfile failed for {}: {:#010x}",
                          WideToUtf8(profile_name), hr);
        }
    } else {
        spdlog::info("AppContainer profile deleted: {}", WideToUtf8(profile_name));
    }
}

std::wstring AppContainerWin::BuildCommandLine(
    uint32_t tab_id,
    ipc::SecurityMode mode,
    const std::string& channel_name,
    const ipc::SessionToken& token,
    const std::wstring& udf_path,
    HWND parent_hwnd)
{
    std::string token_hex;
    token_hex.reserve(64);
    for (uint8_t b : token) {
        char buf[3];
        snprintf(buf, sizeof(buf), "%02x", b);
        token_hex += buf;
    }

    std::wstring cmd;
    cmd += L"\"ghost_renderer.exe\"";
    cmd += L" --tab-id=" + std::to_wstring(tab_id);
    cmd += L" --mode=" + std::to_wstring(static_cast<int>(mode));
    cmd += L" --ipc-channel=" + ToWide(channel_name);
    cmd += L" --token=" + ToWide(token_hex);
    cmd += L" --udf=\"" + udf_path + L"\"";
    if (parent_hwnd) {
        wchar_t buf[64];
        swprintf_s(buf, L" --parent-hwnd=0x%p", parent_hwnd);
        cmd += buf;
    }
    return cmd;
}

} // namespace ghost::isolation