// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_WEB_DATA_CACHE_HPP
#define EDI_APP_WEB_DATA_CACHE_HPP

#include <QStringList>

#include <functional>
#include <string>
#include <vector>

// The browser's persistent copy of the linked-data cache (edi ADR-0130): verified entries kept in the origin private
// file system, named by IndexedDB records, shared by every tab of the origin. The core's cache stays in the page's
// memory file system as before; these calls copy whole entries out after the core has checked them and back in
// before it looks, and the core checks what comes back as it checks any cached file. Outside the browser build, and
// in a browser without the origin private file system, IndexedDB or Web Locks, each call does nothing and answers
// at once.
namespace edi_app::web_data_cache {

// One linked entry as its link names it: its digest, the names its links read it by (a single file's), whether it is
// a folder (its file list's digest), and its block table's digest if it has one.
struct Wanted {
    std::string digest;
    std::vector<std::string> names;
    bool folder = false;
    std::string blocks;
};

// What a restore or publish found worth telling the user, already in words.
using Done = std::function<void(const QStringList& messages)>;

// Records the digests this tab holds (every open project's), before any lookup that depends on them.
void hold(const std::vector<std::string>& digests);
// Brings back the kept entries `wanted` names that the memory cache lacks, each whole or not at all, within the
// tab's full-read bound; `done` once every one has been tried.
void restore(const std::vector<Wanted>& wanted, const Done& done);
// Keeps the memory cache's entries `entries` names, each only once its files hash as the link says (a file and its
// block table, or a folder's complete list and the members it names); an entry the origin's storage cannot take
// stays for this session only.
void publish(const std::vector<Wanted>& entries, const Done& done);
// Removes every kept entry no tab holds and `keep` does not name.
void clear(const std::vector<std::string>& keep, const std::function<void()>& done = {});
// The bytes `clear(keep)` would remove, to `done`: 0 outside the browser or without its storage.
void measure(const std::vector<std::string>& keep, const std::function<void(qint64)>& done);
// Holds the kept entries to their limit, least recently used first, never one a live tab holds.
void evict(const std::function<void()>& done = {});

}  // namespace edi_app::web_data_cache

#endif  // EDI_APP_WEB_DATA_CACHE_HPP
