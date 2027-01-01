#pragma once
#include <WebView2.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/com.h"
#include "core/store.h"

namespace ghost::app {

// A page wants to download something. Cancelled unless Accept() was called, so
// no path through the code can leave a download running unnoticed.
struct DownloadRequest {
    ComPtr<ICoreWebView2DownloadStartingEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
    ComPtr<ICoreWebView2DownloadOperation> operation;
    std::string url;
    std::wstring path;  // suggested by WebView2, in the user's Downloads folder

    void Accept() {
        args->put_ResultFilePath(path.c_str());
        Finish();
    }
    ~DownloadRequest() {
        if (!deferral) return;
        args->put_Cancel(TRUE);
        Finish();
    }

private:
    void Finish() {
        deferral->Complete();
        deferral.reset();
    }
};

// Running downloads plus the list shown on the Downloads page. Private ones
// exist only in memory.
class DownloadManager {
public:
    // `tab_finished` runs when a tab has no running download left. Both are
    // called from WebView2 events.
    DownloadManager(Store& store, std::function<void()> changed, std::function<void(TabId)> tab_finished);

    void Start(TabId tab, SecurityMode mode, DownloadRequest& request);
    void Pause(uint32_t id);
    void Resume(uint32_t id);
    void Cancel(uint32_t id);
    void CancelAll();
    void Remove(uint32_t id);
    void RemoveFinished();
    // The tab's browser process died, and its downloads with it.
    void Abandon(TabId tab);

    const Download* Find(uint32_t id) const;
    std::vector<Download> List() const;  // newest first
    int running() const;
    int percent() const;  // of all running downloads, -1 when unknown
    bool TabBusy(TabId tab) const;

private:
    struct Entry {
        Download info;
        TabId tab = 0;
        ComPtr<ICoreWebView2DownloadOperation> operation;
    };
    Entry* FindEntry(uint32_t id);
    void Refresh(uint32_t id);
    void Finish(Entry& entry, DownloadState state);

    Store& store_;
    std::function<void()> changed_;
    std::function<void(TabId)> tab_finished_;
    std::vector<Entry> entries_;  // oldest first
    uint32_t next_id_ = 1;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace ghost::app
