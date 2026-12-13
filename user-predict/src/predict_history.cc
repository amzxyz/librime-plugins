// Native port of user_predict.lua. See LICENSE and NOTICE.
#include "predict_history.h"

#include <rime/deployer.h>
#include <rime/dict/user_db.h>
#include <rime/service.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <utility>

namespace rime::user_predict {
namespace {
constexpr int kMaxCount = 2147483000;

// DbAccessor::failed() exists in upstream librime, but was removed from the
// EVO accessor contract. Preserve upstream error reporting when available.
template <typename T, typename = void>
struct HasFailed : std::false_type {};
template <typename T>
struct HasFailed<T, std::void_t<decltype(std::declval<T&>().failed())>>
    : std::true_type {};
template <typename T>
bool Failed(T& accessor) {
  if constexpr (HasFailed<T>::value)
    return accessor.failed();
  return false;
}

bool Known(const vector<Choice>& menu, const string& text) {
  return std::any_of(menu.begin(), menu.end(),
                     [&](const Choice& c) { return c.text == text; });
}
// Equal counts retain the database's iteration order.
void Offer(vector<Choice>* menu, size_t first, size_t limit, Choice choice) {
  if (menu->size() == limit && menu->back().count >= choice.count)
    return;
  auto from = menu->begin() + first;
  auto at = std::find_if(from, menu->end(), [&](const Choice& old) {
    return old.count < choice.count;
  });
  menu->insert(at, std::move(choice));
  if (menu->size() > limit)
    menu->pop_back();
}
}  // namespace

static int ParseCount(const string& raw) {
  if (raw.compare(0, 2, "c=") != 0)
    return 0;
  int n = 0;
  auto result = std::from_chars(raw.data() + 2, raw.data() + raw.size(), n);
  return result.ec == std::errc{} ? n : 0;
}
int Count(const std::optional<string>& raw) {
  return raw ? ParseCount(*raw) : 0;
}
int NextCount(int count) {
  return static_cast<int>(
      std::min<int64_t>(kMaxCount, std::abs(int64_t(count)) + 1));
}

an<History> History::Open(const string& name) {
  if (name.empty() || name == "." || name == ".." ||
      name.find_first_of("/\\:") != string::npos ||
      std::any_of(name.begin(), name.end(),
                  [](unsigned char c) { return c < 32; }))
    return nullptr;
  using Key = std::pair<path, string>;
  static std::mutex pool_mutex;
  static map<Key, weak<History>> pool;
  std::lock_guard<std::mutex> lock(pool_mutex);
  const Key key{Service::instance().deployer().user_data_dir, name};
  for (auto i = pool.begin(); i != pool.end();) {
    if (i->second.expired())
      i = pool.erase(i);
    else
      ++i;
  }
  auto found = pool.find(key);
  if (found != pool.end()) {
    if (auto live = found->second.lock())
      return live;
  }
  auto* factory = UserDb::Require("userdb");
  if (!factory)
    return nullptr;
  the<Db> db(factory->Create(name));
  if (!db || !db->Open())
    return nullptr;
  an<History> history(new History(std::move(db)));
  pool[key] = history;
  return history;
}

void Reads::Bind(uint64_t version,
                 const string& long_key,
                 const string& short_key) {
  if (revision == version && full == long_key && shorter == short_key)
    return;
  groups.clear();
  scores.clear();
  older.clear();
  revision = version;
  full = long_key;
  shorter = short_key;
}

std::optional<Rows> History::Scan(
    const string& prefix,
    const function<void(const string&, const string&)>& visit) {
  auto cursor = db_->Query(prefix);
  if (!cursor)
    return std::nullopt;
  std::optional<Rows> rows(std::in_place);
  string key, value;
  while (cursor->GetNextRecord(&key, &value)) {
    auto word = key.substr(prefix.size());
    if (rows && rows->size() == kGroupLimit) {
      rows.reset();
      if (!visit)
        break;
    }
    if (rows)
      rows->emplace(word, value);
    if (visit)
      visit(word, value);
  }
  if (Failed(*cursor))
    rows.reset();
  return rows;
}

std::optional<string> History::Value(Reads& reads,
                                     const string& prefix,
                                     const string& word,
                                     bool batch) {
  if (prefix.empty())
    return std::nullopt;
  auto group = reads.groups.find(prefix);
  if (group == reads.groups.end() && batch)
    group = reads.groups.emplace(prefix, Scan(prefix, {})).first;
  if (group != reads.groups.end() && group->second) {
    auto row = group->second->find(word);
    if (row != group->second->end())
      return row->second;
    return std::nullopt;
  }
  string raw;
  if (db_->Fetch(prefix + word, &raw))
    return raw;
  return std::nullopt;
}

Score History::GetScore(Reads& reads, const string& word, bool batch) {
  for (const auto* scores : {&reads.scores, &reads.older}) {
    auto it = scores->find(word);
    if (it != scores->end())
      return it->second;
  }
  Score score;
  score.raw = Value(reads, reads.full, word, batch);
  score.full = std::max(0, Count(score.raw));
  if (!score.full)
    score.shorter =
        std::max(0, Count(Value(reads, reads.shorter, word, batch)));
  if (reads.scores.size() == kWindow) {
    reads.older.swap(reads.scores);
    reads.scores.clear();
  }
  reads.scores.emplace(word, score);
  return score;
}

void History::Observe(const string& key, size_t hits, vector<Change>* changes) {
  string value;
  std::optional<string> previous;
  if (db_->Fetch(key, &value))
    previous = std::move(value);
  int count = Count(previous);
  if (count < 0)
    return;
  const size_t total = std::min<size_t>(kMaxCount, hits) + size_t(count);
  Write(key, previous, static_cast<int>(std::min<size_t>(kMaxCount, total)),
        changes);
}

bool History::Write(const string& key,
                    const std::optional<string>& previous,
                    int count,
                    vector<Change>* changes) {
  const auto value = "c=" + std::to_string(count) + " d=0 t=0";
  if (previous == value || !db_->Update(key, value))
    return false;
  if (changes)
    changes->push_back({key, previous, value});
  ++revision;
  return true;
}
void History::Undo(const Change& change) {
  string current;
  if (db_->Fetch(change.key, &current) && current == change.written &&
      (change.previous ? db_->Update(change.key, *change.previous)
                       : db_->Erase(change.key)))
    ++revision;
}

void History::AppendHistory(Reads& reads,
                            const string& prefix,
                            size_t limit,
                            const function<bool(const string&)>& allowed,
                            vector<Choice>* menu) {
  if (prefix.empty() || menu->size() >= limit)
    return;
  const size_t first = menu->size();
  reads.groups[prefix] =
      Scan(prefix, [&](const string& word, const string& raw) {
        const int count = ParseCount(raw);
        if (count > 0 && (menu->size() < limit || count > menu->back().count) &&
            allowed(word) && !Known(*menu, word))
          Offer(menu, first, limit, {word, count, {}});
      });
}

bool History::AppendVerses(const string& text,
                           size_t limit,
                           vector<Choice>* menu) {
  if (text.empty() || !limit)
    return false;
  if (!has_verses_.has_value()) {
    auto cursor = db_->Query("S;");
    string key, value;
    if (!cursor)
      return false;
    const bool present = cursor->GetNextRecord(&key, &value);
    if (Failed(*cursor))
      return false;
    has_verses_ = present;
  }
  if (!*has_verses_)
    return false;
  const string prefix = "S;" + text;
  auto cursor = db_->Query(prefix);
  if (!cursor)
    return false;
  // The input was validated as Han text. Count UTF-8 leading bytes up to two.
  bool single =
      std::none_of(text.begin() + 1, text.end(),
                   [](unsigned char ch) { return (ch & 0xc0) != 0x80; });
  string key, value;
  std::optional<size_t> suffix;
  while (cursor->GetNextRecord(&key, &value)) {
    auto boundary = key.find(kSeparator, prefix.size());
    if (boundary == string::npos)
      continue;
    bool exact = boundary == prefix.size();
    if (!exact && !suffix) {
      suffix = menu->size();
      if (single || *suffix == limit)
        break;
    }
    const int count = ParseCount(value);
    if (count <= 0)
      continue;
    string word = exact ? key.substr(boundary + 2)
                        : key.substr(prefix.size(), boundary - prefix.size());
    if (word == "-" || word.empty())
      continue;
    const size_t first = suffix.value_or(0);
    auto prior = std::find_if(menu->begin(), menu->end(),
                              [&](const Choice& c) { return c.text == word; });
    if (prior != menu->end()) {
      if (prior < menu->begin() + first || prior->count >= count)
        continue;
      menu->erase(prior);
    }
    Offer(menu, first, limit, {word, count, exact ? word : text + word});
  }
  return suffix.has_value();
}
}  // namespace rime::user_predict
