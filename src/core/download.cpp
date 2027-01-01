#include "core/download.h"

#include <algorithm>
#include <iterator>

namespace ghost {

std::string_view DownloadStateName(DownloadState s) {
    switch (s) {
        case DownloadState::Active: return "active";
        case DownloadState::Paused: return "paused";
        case DownloadState::Done: return "done";
        case DownloadState::Cancelled: return "cancelled";
        case DownloadState::Failed: return "failed";
    }
    return "failed";
}

std::string_view FileNameOf(std::string_view path) {
    const auto at = path.find_last_of("/\\");
    return at == path.npos ? path : path.substr(at + 1);
}

bool IsRiskyFile(std::string_view path) {
    static constexpr std::string_view kTypes[] = {
        "appinstaller", "application", "appref-ms", "appx", "appxbundle", "bat", "chm", "cmd", "com", "cpl", "diagcab", "dll", "docm", "dotm",
        "drv", "exe", "gadget", "hta", "img", "inf", "ins", "iso", "jar", "jnlp", "js", "jse", "lnk", "mht", "msc", "msi", "msix", "msixbundle",
        "msp", "mst", "ocx", "one", "pif", "potm", "ppam", "ppsm", "pptm", "ps1", "ps1xml", "ps2", "psc1", "psd1", "psm1", "py", "pyw", "pyz", "rdp", "reg",
        "scf", "scr", "sct", "search-ms", "settingcontent-ms", "shb", "sldm", "sys", "theme", "themepack", "url", "vb", "vbe", "vbs", "vhd",
        "vhdx", "website", "ws", "wsc", "wsf", "wsh", "xbap", "xlam", "xll", "xlsm", "xltm", "xps",
    };
    auto name = FileNameOf(path);
    // Windows ignores dots and spaces at the end, so "a.exe. " runs as a.exe.
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.remove_suffix(1);
    const auto dot = name.rfind('.');
    if (dot == name.npos) return false;
    std::string type(name.substr(dot + 1));
    for (char& c : type)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return std::find(std::begin(kTypes), std::end(kTypes), type) != std::end(kTypes);
}

}  // namespace ghost
