#include "app/downloads.h"

#include <algorithm>
#include <ctime>
#include <utility>

#include "app/win_util.h"

namespace ghost::app {

DownloadManager::DownloadManager(Store& store, std::function<void()> changed, std::function<void(TabId)> tab_finished)
    : store_(store), changed_(std::move(changed)), tab_finished_(std::move(tab_finished)) {
    auto saved = store_.Downloads(500);
    std::reverse(saved.begin(), saved.end());
    for (auto& d : saved) {
        d.id = next_id_++;
        entries_.push_back({std::move(d), 0, nullptr});
    }
}

void DownloadManager::Start(TabId tab, SecurityMode mode, DownloadRequest& request) {
    Entry entry;
    entry.tab = tab;
    entry.operation = request.operation;
    entry.info.id = next_id_++;
    entry.info.mode = mode;
    entry.info.url = request.url;
    entry.info.path = ToUtf8(request.path);
    entry.info.started = static_cast<int64_t>(std::time(nullptr));
    INT64 total = 0;
    if (SUCCEEDED(entry.operation->get_TotalBytesToReceive(&total)) && total > 0) entry.info.total = total;
    entry.info.row = store_.AddDownload(entry.info);
    const uint32_t id = entry.info.id;
    const auto operation = entry.operation;
    entries_.push_back(std::move(entry));

    EventRegistrationToken token{};
    const auto refresh = [this, id, alive = std::weak_ptr<bool>(alive_)](ICoreWebView2DownloadOperation*, IUnknown*) {
        if (!alive.expired()) Refresh(id);
    };
    operation->add_BytesReceivedChanged(GHOST_CALLBACK(ICoreWebView2BytesReceivedChangedEventHandler, refresh), &token);
    operation->add_StateChanged(GHOST_CALLBACK(ICoreWebView2StateChangedEventHandler, refresh), &token);
    request.Accept();
    Refresh(id);
}

DownloadManager::Entry* DownloadManager::FindEntry(uint32_t id) {
    for (auto& e : entries_)
        if (e.info.id == id) return &e;
    return nullptr;
}
const Download* DownloadManager::Find(uint32_t id) const {
    for (const auto& e : entries_)
        if (e.info.id == id) return &e.info;
    return nullptr;
}

void DownloadManager::Refresh(uint32_t id) {
    auto* e = FindEntry(id);
    if (!e || !e->operation) return;
    INT64 bytes = 0;
    COREWEBVIEW2_DOWNLOAD_STATE state{};
    e->operation->get_BytesReceived(&bytes);
    e->operation->get_State(&state);
    e->info.received = bytes;
    if (state == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) {
        Finish(*e, DownloadState::Done);
    } else if (state == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) {
        COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON reason{};
        e->operation->get_InterruptReason(&reason);
        if (reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_PAUSED) {
            e->info.state = DownloadState::Paused;
            changed_();
        } else {
            const bool cancelled = reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_CANCELED || reason == COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON_USER_SHUTDOWN;
            Finish(*e, cancelled ? DownloadState::Cancelled : DownloadState::Failed);
        }
    } else {
        e->info.state = DownloadState::Active;
        changed_();
    }
}

void DownloadManager::Finish(Entry& entry, DownloadState state) {
    entry.info.state = state;
    entry.operation.reset();
    store_.UpdateDownload(entry.info);
    const TabId tab = std::exchange(entry.tab, 0);
    changed_();
    if (tab && !TabBusy(tab)) tab_finished_(tab);
}

void DownloadManager::Pause(uint32_t id) {
    auto* e = FindEntry(id);
    if (!e || !e->operation) return;
    const auto operation = e->operation;
    operation->Pause();
    Refresh(id);
}
void DownloadManager::Resume(uint32_t id) {
    auto* e = FindEntry(id);
    if (!e || !e->operation) return;
    const auto operation = e->operation;
    operation->Resume();
    Refresh(id);
}
void DownloadManager::Cancel(uint32_t id) {
    auto* e = FindEntry(id);
    if (!e || !e->operation) return;
    const auto operation = e->operation;
    operation->Cancel();  // also deletes the partial file
    // The event may already have finished the entry.
    if (e = FindEntry(id); e && e->operation) Finish(*e, DownloadState::Cancelled);
}
void DownloadManager::CancelAll() {
    std::vector<uint32_t> ids;
    for (const auto& e : entries_)
        if (InProgress(e.info)) ids.push_back(e.info.id);
    for (const auto id : ids) Cancel(id);
}

void DownloadManager::Remove(uint32_t id) {
    std::erase_if(entries_, [&](const Entry& e) {
        if (e.info.id != id || InProgress(e.info)) return false;
        if (e.info.row) store_.RemoveDownload(e.info.row);
        return true;
    });
    changed_();
}
void DownloadManager::RemoveFinished() {
    std::erase_if(entries_, [&](const Entry& e) {
        if (InProgress(e.info)) return false;
        if (e.info.row) store_.RemoveDownload(e.info.row);
        return true;
    });
    changed_();
}

void DownloadManager::Abandon(TabId tab) {
    for (auto& e : entries_) {
        if (e.tab != tab || !InProgress(e.info)) continue;
        e.tab = 0;
        Finish(e, DownloadState::Failed);
    }
}

std::vector<Download> DownloadManager::List() const {
    std::vector<Download> out;
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) out.push_back(it->info);
    return out;
}

int DownloadManager::running() const {
    return static_cast<int>(std::count_if(entries_.begin(), entries_.end(), [](const Entry& e) { return InProgress(e.info); }));
}

int DownloadManager::percent() const {
    int64_t received = 0, total = 0;
    for (const auto& e : entries_) {
        if (!InProgress(e.info)) continue;
        if (e.info.total <= 0) return -1;
        received += e.info.received;
        total += e.info.total;
    }
    return total > 0 ? static_cast<int>(std::clamp<int64_t>(received * 100 / total, 0, 100)) : -1;
}

bool DownloadManager::TabBusy(TabId tab) const {
    return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.tab == tab && InProgress(e.info); });
}

}  // namespace ghost::app
