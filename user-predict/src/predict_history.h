// Native port of user_predict.lua. See LICENSE and NOTICE.
#pragma once

#include <rime/dict/db.h>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace rime::user_predict {
inline constexpr size_t kGroupLimit = 10;
inline constexpr size_t kWindow = 50;
inline constexpr char kSeparator[] = " \t";
using Rows = std::unordered_map<string, string>;
struct Choice {
  string text;
  int count;
  string verse;  // Text to continue after selecting this static suggestion.
};
struct Change {
  string key;
  std::optional<string> previous;
  string written;
};
struct Score {
  int full = 0;
  int shorter = 0;
  std::optional<string> raw;
};
struct Reads {
  uint64_t revision = 0;
  string full, shorter;
  std::unordered_map<string, std::optional<Rows>> groups;
  std::unordered_map<string, Score> scores, older;
  void Bind(uint64_t version, const string& long_key, const string& short_key);
};

class History {
 public:
  static an<History> Open(const string& name);
  // A caller holds the lock over one ranking, learning or undo operation.
  std::mutex mutex;
  uint64_t revision = 1;
  std::optional<string> Value(Reads& reads,
                              const string& prefix,
                              const string& word,
                              bool batch = false);
  Score GetScore(Reads& reads, const string& word, bool batch);
  void Observe(const string& key, size_t hits, vector<Change>* changes);
  bool Write(const string& key,
             const std::optional<string>& previous,
             int count,
             vector<Change>* changes = nullptr);
  void Undo(const Change& change);
  void AppendHistory(Reads& reads,
                     const string& prefix,
                     size_t limit,
                     const function<bool(const string&)>& allowed,
                     vector<Choice>* menu);
  bool AppendVerses(const string& text, size_t limit, vector<Choice>* menu);

 private:
  explicit History(the<Db> db) : db_(std::move(db)) {}
  std::optional<Rows> Scan(
      const string& prefix,
      const function<void(const string&, const string&)>& visit);
  the<Db> db_;
  std::optional<bool> has_verses_;
};

int Count(const std::optional<string>& raw);
int NextCount(int count);
}  // namespace rime::user_predict
