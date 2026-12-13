// Native port of user_predict.lua. See LICENSE and NOTICE.
#include "predict_session.h"

#include <X11/keysym.h>
#include <rime/config.h>
#include <rime/context.h>
#include <rime/deployer.h>
#include <rime/engine.h>
#include <rime/gear/translator_commons.h>
#include <rime/key_event.h>
#include <rime/schema.h>
#include <rime/service.h>
#include <rime/translation.h>
#include <utf8.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <tuple>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace rime::user_predict {
namespace {
constexpr char kTag[] = "user_predict";
const string kNumber = string("A;#NUM") + kSeparator;
const string kEmpty;
const char kTerminalSymbols[] = "，。？！～";
const char kTerminalParticles[] =
    "吧呢吗啦嘛呀恩欸哒哈哇啊哦噢咯呗哟呦哎嗯么啥谁哪里儿了的过好行对成";
const char kClassifiers[] =
    "百千万亿个多只名位口头匹条群批伙张把件台部块根颗粒滴片朵面扇顶栋座所辆艘架"
    "盏支枝杆双对副套打串束排阵堆叠摞扎杯瓶盒包份碗锅盆桶袋罐盘次场局回趟顿番遍"
    "声项宗桩款步招年月天周岁秒分刻代期届任夜季本册篇首句段卷幅节堂门帖字行米寸"
    "尺里斤两吨克升元角毛笔";
std::mutex sessions_mutex;
map<Engine*, weak<Session>> sessions;

bool Owned(Context* ctx) {
  const auto& comp = ctx->composition();
  return !comp.empty() && comp.back().HasTag(kTag);
}
bool Eligible(const an<Candidate>& c) {
  return c->type() == "phrase" || c->type() == "user_phrase";
}
bool NextHan(string::const_iterator& i, string::const_iterator end) {
  uint32_t c;
  return utf8::internal::validate_next(i, end, c) == utf8::internal::UTF8_OK &&
         ((c >= 0x4e00 && c <= 0x9fff) || (c >= 0x3400 && c <= 0x4dbf) ||
          (c >= 0x20000 && c <= 0x2a6df) || (c >= 0x2a700 && c <= 0x2ee5f) ||
          (c >= 0x30000 && c <= 0x323af) || (c >= 0xf900 && c <= 0xfaff) ||
          (c >= 0x2f800 && c <= 0x2fa1f));
}
size_t HanLength(const string& word) {
  size_t length = 0;
  auto i = word.begin();
  while (i != word.end()) {
    if (!NextHan(i, word.end()))
      return 0;
    ++length;
  }
  return length;
}

// Only reuse boundaries that reconstruct the visible commit. A conversion
// filter can change the text of a genuine Sentence without preserving them.
vector<string> CommittedWords(const Context& ctx, const string& text) {
  const auto& comp = ctx.composition();
  vector<string> parts;
  for (const auto& segment : comp) {
    auto cand = segment.GetSelectedCandidate();
    if (!cand)
      continue;
    auto genuine = Candidate::GetGenuineCandidate(cand);
    auto sentence = As<Sentence>(genuine);
    if (sentence && sentence->size() > 1 && sentence->text() == cand->text()) {
      for (const auto& entry : sentence->components())
        parts.push_back(entry.text);
    } else if (comp.size() > 1 &&
               (As<Phrase>(genuine) || segment.HasTag("punct"))) {
      parts.push_back(cand->text());
    } else {
      return {};
    }
  }
  if (parts.size() < 2)
    return {};
  size_t pos = 0;
  for (const auto& part : parts) {
    if (part.empty() || text.compare(pos, part.size(), part) != 0)
      return {};
    pos += part.size();
  }
  if (pos != text.size())
    return {};
  return parts;
}
int Digit(int code) {
  if (code >= XK_0 && code <= XK_9)
    return code - XK_0;
  if (code >= XK_KP_0 && code <= XK_KP_9)
    return code - XK_KP_0;
  return -1;
}
string LowerAscii(string value) {
  for (auto& c : value)
    if (c >= 'A' && c <= 'Z')
      c += 'a' - 'A';
  return value;
}
bool Mobile() {
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
  return true;
#else
  const auto& d = Service::instance().deployer();
  static const set<string> names = {"wanxiang.pinyin.ime",
                                    "中州鹅",
                                    "trime",
                                    "lyraime",
                                    "hamster",
                                    "hamster3",
                                    "kime",
                                    "rimes_ios"};
  if (names.count(LowerAscii(d.distribution_code_name)) ||
      names.count(LowerAscii(d.distribution_name)))
    return true;
  if (auto root = std::getenv("ANDROID_ROOT");
      root && string(root) == "/system")
    return true;
  for (const path* dir : {&d.user_data_dir, &d.shared_data_dir}) {
    auto p = LowerAscii(dir->generic_to_utf8_string());
    for (const char* base :
         {"/data/user/", "/data/user_de/", "/data/data/", "/data/storage/",
          "/data/media/", "/sdcard/", "/mnt/sdcard/", "/storage/emulated/",
          "/storage/self/primary/", "/private/var/mobile/", "/var/mobile/",
          "/private/var/containers/", "/var/containers/"})
      if (p.find(base) == 0)
        return true;
    if (p.find("/library/developer/coresimulator/devices/") != string::npos)
      return true;
    if (p.size() >= 19 && p.compare(0, 9, "/storage/") == 0 && p[13] == '-' &&
        p[18] == '/' && p.find_first_not_of("0123456789abcdef", 9) == 13 &&
        p.find_first_not_of("0123456789abcdef", 14) == 18)
      return true;
  }
  return false;
#endif
}
set<string> ReadCharacters(Config* config, const string& path, string chars) {
  if (auto list = config->GetList(path)) {
    chars.clear();
    for (size_t i = 0; i < list->size(); ++i)
      if (auto value = list->GetValueAt(i))
        chars += value->str();
  } else if (config->GetItem(path)) {
    chars.clear();
    config->GetString(path, &chars);
  }
  set<string> result;
  for (auto i = chars.begin(); i != chars.end();) {
    auto start = i;
    if (utf8::internal::validate_next(i, chars.end()) !=
        utf8::internal::UTF8_OK)
      break;
    result.emplace(start, i);
  }
  return result;
}

// The input already consumed to rank one window remains available in order.
// Page two and subsequent pages can continue to pull lazily from the source.
class RankedTranslation : public Translation {
 public:
  RankedTranslation(CandidateList head, an<Translation> tail)
      : head_(std::move(head)), tail_(std::move(tail)) {
    set_exhausted(head_.empty() && tail_->exhausted());
  }
  bool Next() override {
    if (exhausted())
      return false;
    if (index_ < head_.size())
      ++index_;
    else
      tail_->Next();
    set_exhausted(index_ == head_.size() && tail_->exhausted());
    return true;
  }
  an<Candidate> Peek() override {
    return index_ < head_.size() ? head_[index_] : tail_->Peek();
  }

 private:
  CandidateList head_;
  an<Translation> tail_;
  size_t index_ = 0;
};
}  // namespace

an<Session> Session::Attach(Engine* engine) {
  std::lock_guard<std::mutex> lock(sessions_mutex);
  for (auto i = sessions.begin(); i != sessions.end();) {
    if (i->second.expired())
      i = sessions.erase(i);
    else
      ++i;
  }
  if (auto live = sessions[engine].lock())
    return live;
  an<Session> state(new Session(engine));
  sessions[engine] = state;
  return state;
}
an<Session> Session::Find(Engine* engine) {
  std::lock_guard<std::mutex> lock(sessions_mutex);
  auto it = sessions.find(engine);
  return it == sessions.end() ? nullptr : it->second.lock();
}
Session::Session(Engine* engine) : engine_(engine), mobile_(Mobile()) {
  auto* config = engine_->schema()->config();
  config->GetString("user_predict/db_name", &db_name_);
  int length = 0;
  if (config->GetInt("user_predict/max_context_length", &length) && length > 0)
    max_context_length_ = length;
  config->GetInt("user_predict/context_timeout", &timeout_);
  config->GetInt("user_predict/max_candidates", &limit_);
  config->GetInt("user_predict/max_predictions", &rounds_);
  config->GetBool("user_predict/enable_fallback_reorder", &fallback_);
  if (!config->GetBool("user_predict/mobile_space", &mobile_space_))
    config->GetBool("super_processor/enable_predict_space", &mobile_space_);
  classifiers_ =
      ReadCharacters(config, "user_predict/custom_classifiers", kClassifiers);
  terminal_symbols_ =
      ReadCharacters(config, "user_predict/terminal_symbols", kTerminalSymbols);
  terminal_particles_ = ReadCharacters(
      config, "user_predict/terminal_particles", kTerminalParticles);
  // Schemas with a digit alphabet can also use this without a Wanxiang marker.
  string alphabet;
  config->GetString("speller/alphabet", &alphabet);
  t9_ = alphabet.find_first_of("23456789") != string::npos &&
        alphabet.find_first_of("abcdefghijklmnopqrstuvwxyz") == string::npos;
  if (auto rules = config->GetList("speller/algebra"))
    for (size_t i = 0; !t9_ && i < rules->size(); ++i)
      if (auto rule = rules->GetValueAt(i))
        t9_ = rule->str().find("ⅱ") != string::npos;
  auto* ctx = engine->context();
  commit_ = ctx->commit_notifier().connect([this](Context* c) {
    if (mode_ != Mode::off)
      Commit(c->GetCommitText(), c);
  });
  delete_ = ctx->delete_notifier().connect([this](Context* c) { Delete(c); });
  unhandled_ = ctx->unhandled_key_notifier().connect(
      [this](Context*, const KeyEvent& key) {
        const int ch = key.keycode();
        if (mode_ != Mode::off && !key.release() && !key.ctrl() && !key.alt() &&
            !key.super() && ch > 0 && ch < 128 && std::ispunct(ch))
          Reset();
      });
  option_ = ctx->option_update_notifier().connect(
      0, [this](Context* c, const string& name) {
        if (name == "ascii_mode") {
          Reset();
          if (c->input().empty() && Owned(c))
            c->Clear();
        } else if (name == "user_predict_off" ||
                   name == "user_predict_reorder" ||
                   name == "user_predict_post")
          UpdateMode();
      });
  UpdateMode();
}
bool Session::Open() {
  if (!store_)
    store_ = History::Open(db_name_);
  return !!store_;
}
void Session::ClearPanel() {
  panel_.clear();
  request_.reset();
  depth_ = 0;
}
void Session::Reset() {
  words_ = {};
  undo_.reset();
  snapshot_.reset();
  reverted_.clear();
  refresh_ = backspacing_ = false;
  reads_ = {};
  ClearPanel();
}
void Session::UpdateMode() {
  auto* ctx = engine_->context();
  Mode mode = Mode::off;
  if (!ctx->get_option("user_predict_off")) {
    if (ctx->get_option("user_predict_reorder"))
      mode = Mode::reorder;
    else if (ctx->get_option("user_predict_post"))
      mode = Mode::post;
  }
  if (mode == mode_)
    return;
  mode_ = mode;
  update_.disconnect();
  Reset();
  if (ctx->input().empty() && Owned(ctx))
    ctx->Clear();
  if (mode_ == Mode::off)
    return;
  Open();
  update_ =
      ctx->update_notifier().connect(0, [this](Context* ctx) { Update(ctx); });
}
bool Session::Expired() const {
  return words_.time != Clock::time_point{} && timeout_ > 0 &&
         Clock::now() - words_.time > std::chrono::milliseconds(timeout_);
}
const string& Session::Prefix() const {
  return words_.number ? (classifiers_.empty() ? kEmpty : kNumber)
                       : words_.full;
}
const string& Session::Shorter() const {
  return words_.number ? kEmpty : words_.shorter;
}
void Session::BindReads() {
  reads_.Bind(store_->revision, Prefix(), Shorter());
}

bool Session::CanLearn(const string& word) const {
  return !Prefix().empty() && (!words_.number || classifiers_.count(word));
}

void Session::Learn(const string& word, bool selected, bool first) {
  if (!CanLearn(word) || !Open())
    return;
  std::lock_guard<std::mutex> lock(store_->mutex);
  const auto& prefix = Prefix();
  BindReads();
  auto* snap = snapshot_ && snapshot_->prefix == prefix ? &*snapshot_ : nullptr;
  const bool member = snap && snap->words.count(word);
  auto learn = [&](const string& key) {
    const bool cached =
        member && key == prefix && snap->revision == store_->revision;
    auto raw =
        cached ? snap->words.at(word).raw : store_->Value(reads_, key, word);
    const int n = Count(raw);
    if (n > 0 && (first || (member && snap->front == word)))
      return;
    if (n <= 0 && !selected) {
      if (!member || (cached && snap->known >= kGroupLimit))
        return;
      if (!cached && snap->words.size() > kGroupLimit) {
        size_t known = 0;
        for (const auto& entry : snap->words)
          if (entry.first != word &&
              Count(store_->Value(reads_, key, entry.first, true)) > 0 &&
              ++known == kGroupLimit)
            return;
      }
    }
    store_->Write(key + word, raw, NextCount(n), &undo_->changes);
  };
  learn(prefix);
  if (!Shorter().empty())
    learn(Shorter());
}

void Session::LearnSentence(const vector<string>& parts) {
  std::unordered_map<string, size_t> hits;
  for (const auto& part : parts) {
    const auto length = HanLength(part);
    if (length ? CanLearn(part)
               : (terminal_symbols_.count(part) && EndsInParticle())) {
      ++hits[Prefix() + part];
      if (!Shorter().empty())
        ++hits[Shorter() + part];
    }
    if (length)
      Advance(part, length);
    else
      words_ = {};
  }
  if (hits.empty() || !Open())
    return;
  std::lock_guard<std::mutex> lock(store_->mutex);
  for (const auto& [key, count] : hits)
    store_->Observe(key, count, &undo_->changes);
}

bool Session::EndsInParticle() const {
  if (words_.number || words_.last.empty())
    return false;
  auto last = words_.last.end();
  utf8::prior(last, words_.last.begin());
  return terminal_particles_.count(string(last, words_.last.end()));
}

void Session::Advance(const string& word, size_t length) {
  words_.number = false;
  words_.shorter.clear();
  if (length > max_context_length_) {
    words_.full.clear();
    words_.last.clear();
    words_.last_length = 0;
    return;
  }
  words_.full = "A;" + word + kSeparator;
  if (words_.last_length &&
      words_.last_length <= max_context_length_ - length) {
    words_.shorter.swap(words_.full);
    words_.full = "A;" + words_.last + word + kSeparator;
  }
  words_.last = word;
  words_.last_length = length;
}

void Session::Commit(const string& word, Context* ctx) {
  const auto length = HanLength(word);
  std::optional<Choice> selected;
  bool first = false;
  if (ctx && Owned(ctx)) {
    auto it = std::find_if(panel_.begin(), panel_.end(),
                           [&](const Choice& c) { return c.text == word; });
    if (it != panel_.end()) {
      selected = *it;
      first = it == panel_.begin();
    }
  }
  const int depth = selected ? depth_ + 1 : 1;
  if (Expired())
    Reset();
  auto parts =
      ctx && !selected &&
              (length > 1 || (!length && ctx->composition().size() > 1))
          ? CommittedWords(*ctx, word)
          : vector<string>();
  // A single dictionary entry can include the final mark in its visible text.
  if (!length && parts.empty() && !word.empty()) {
    auto pos = word.size() - 1;
    while (pos && utf8::internal::is_trail(word[pos]))
      --pos;
    auto symbol = word.substr(pos);
    if (terminal_symbols_.count(symbol)) {
      auto stem = word.substr(0, pos);
      if (HanLength(stem))
        parts.push_back(std::move(stem));
      if (!pos || !parts.empty())
        parts.push_back(std::move(symbol));
    }
  }
  if (!length && parts.empty()) {
    Reset();
    words_.number =
        !word.empty() && word.find_first_not_of("0123456789") == string::npos;
    return;
  }
  undo_ = Undo{words_, {}};
  if (parts.empty()) {
    if (!selected || selected->verse.empty())
      Learn(word, selected.has_value(), first);
    Advance(word, length);
  } else if (selected && !selected->verse.empty()) {
    words_ = {};
  } else {
    LearnSentence(parts);
  }
  words_.time = Clock::now();
  reverted_.clear();
  snapshot_.reset();
  ClearPanel();
  if (!length && !HanLength(parts.back()))
    return;
  if (mode_ == Mode::post && limit_ > 0 && depth <= rounds_) {
    const auto& tail = length ? word : parts.back();
    string verse = selected && !selected->verse.empty() ? selected->verse
                                                        : words_.verse + tail;
    string fallback = verse == tail ? "" : tail;
    request_ = Request{std::move(verse), std::move(fallback), depth};
  }
  words_.verse.clear();
}

void Session::ReadDirectSymbol(Context* ctx) {
  // Engine::CommitText bypasses the composition commit notifier. Quick symbols
  // clear the context afterwards.
  if (!ctx->input().empty() || (words_.last.empty() && !words_.number) ||
      ctx->commit_history().empty())
    return;
  const auto& record = ctx->commit_history().back();
  if (record.type != "raw")
    return;
  if (terminal_symbols_.count(record.text))
    Commit(record.text, nullptr);
  else if (record.text.size() == 1 &&
           std::ispunct(static_cast<unsigned char>(record.text[0])))
    Reset();
  else if (record.text.size() > 1 && !HanLength(record.text) &&
           record.text.find_first_not_of("0123456789") != string::npos)
    Reset();
}

void Session::Update(Context* ctx) {
  if (!request_)
    ReadDirectSymbol(ctx);
  auto request = std::exchange(request_, std::nullopt);
  if (request && ctx->input().empty() && ctx->composition().empty() &&
      mode_ == Mode::post && Open()) {
    vector<Choice> menu;
    {
      std::lock_guard<std::mutex> lock(store_->mutex);
      string& text = request->text;
      bool extends = store_->AppendVerses(text, limit_, &menu);
      if (menu.empty() && !request->fallback.empty()) {
        text = std::move(request->fallback);
        extends = store_->AppendVerses(text, limit_, &menu);
      }
      if (extends)
        words_.verse = text;
      BindReads();
      auto allowed = [this](const string& word) {
        auto first = word.begin();
        return (first != word.end() && NextHan(first, word.end())) ||
               (terminal_symbols_.count(word) && EndsInParticle());
      };
      store_->AppendHistory(reads_, Prefix(), limit_, allowed, &menu);
      store_->AppendHistory(reads_, Shorter(), limit_, allowed, &menu);
    }
    Segment segment(0, 0);
    segment.tags = {"placeholder", "prediction", kTag};
    if (!menu.empty() && ctx->composition().AddSegment(std::move(segment))) {
      panel_ = std::move(menu);
      depth_ = request->depth;
    }
  } else if (!panel_.empty() && (!ctx->input().empty() || !Owned(ctx)))
    ClearPanel();
}
void Session::Delete(Context* ctx) {
  if (mode_ == Mode::off)
    return;
  auto cand = ctx->GetSelectedCandidate();
  if (!cand)
    return;
  const bool owned = Owned(ctx) && !panel_.empty();
  if (!owned && !Eligible(cand))
    return;
  const string word = cand->text();
  const bool manual =
      owned && std::any_of(panel_.begin(), panel_.end(), [&](const Choice& c) {
        return c.text == word && !c.verse.empty();
      });
  if (!manual && !Prefix().empty() && Open()) {
    std::lock_guard<std::mutex> lock(store_->mutex);
    BindReads();
    for (const auto* prefix : {&Prefix(), &Shorter()}) {
      auto raw = store_->Value(reads_, *prefix, word);
      if (raw)
        store_->Write(*prefix + word, raw, -NextCount(Count(raw)));
    }
  }
  snapshot_.reset();
  if (owned) {
    Reset();
    ctx->Clear();
  } else
    refresh_ = true;
}
void Session::UndoCommit() {
  auto undo = std::exchange(undo_, std::nullopt);
  if (!undo || Expired())
    return;
  if (store_ && !undo->changes.empty()) {
    std::lock_guard<std::mutex> lock(store_->mutex);
    for (const auto& change : undo->changes)
      store_->Undo(change);
  }
  words_ = std::move(undo->words);
  snapshot_.reset();
}
ProcessResult Session::Process(const KeyEvent& key) {
  if (mode_ == Mode::off)
    return kNoop;
  auto* ctx = engine_->context();
  if (refresh_) {
    refresh_ = false;
    ctx->RefreshNonConfirmedComposition();
  }
  if (key.release())
    return kNoop;
  ReadDirectSymbol(ctx);
  const int code = key.keycode(), digit = Digit(code);
  const bool plain = key.modifier() == 0, back = plain && code == XK_BackSpace;
  const bool modified = key.ctrl() || key.alt() || key.super();
  if (!panel_.empty() && Owned(ctx)) {
    if (back || (plain && code == XK_Escape)) {
      ctx->Clear();
      if (!back)
        undo_.reset();
      return kAccepted;
    }
    if (digit >= 0 || code == XK_space) {
      if (key.modifier() & ~(kLockMask | kMod2Mask))
        return kNoop;
      if (code == XK_space) {
        if (!mobile_ || !mobile_space_)
          return kNoop;
        engine_->CommitText(" ");
        ctx->Clear();
        return kAccepted;
      }
      if (!mobile_) {
        const int size = engine_->schema()->page_size();
        const int offset = (digit + 9) % 10;
        size_t index = ctx->composition().back().selected_index;
        if (offset < size)
          ctx->Select(index - index % size + offset);
        return kAccepted;
      }
      ctx->composition().pop_back();
      ClearPanel();
    } else if ((plain && (code == XK_Return || code == XK_KP_Enter)) ||
               (!modified && code > XK_space &&
                (code < 0xff00 || code > 0xffff)))
      ctx->Clear();
    else
      return kNoop;
  }
  const bool composing = ctx->IsComposing();
  if (back) {
    if (!backspacing_ && composing && !ctx->input().empty())
      reverted_ = reverted_ == ctx->input() ? string() : ctx->input();
    backspacing_ = true;
    if (!composing) {
      words_.number = false;
      UndoCommit();
    }
  } else if (!modified && (plain || !key.shift())) {
    backspacing_ = false;
    undo_.reset();
    if (digit >= 0 && !composing && !t9_)
      words_.number = true;
  }
  return kNoop;
}
an<Translation> Session::Translate(const string& input,
                                   const Segment& segment) const {
  if (!input.empty() || !segment.HasTag(kTag) || panel_.empty())
    return nullptr;
  auto result = New<FifoTranslation>();
  for (const auto& choice : panel_)
    result->Append(New<SimpleCandidate>("predict", segment.start, segment.end,
                                        choice.text));
  return result;
}
void Session::Rank(CandidateList* window, size_t end) {
  vector<size_t> slots;
  size_t shortest = words_.number ? 1 : 0;
  for (size_t i = 0; i < window->size(); ++i) {
    const auto& c = (*window)[i];
    if (c->end() != end || !Eligible(c))
      continue;
    const size_t length = HanLength(c->text());
    if (!length)
      continue;
    if (!shortest || length < shortest) {
      shortest = length;
      slots.clear();
    }
    if (length == shortest)
      slots.push_back(i);
  }
  snapshot_.reset();
  if (slots.empty())
    return;
  snapshot_ = Snapshot{};
  auto& snap = *snapshot_;
  snap.prefix = Prefix();
  snap.front = (*window)[slots.front()]->text();
  if (mode_ == Mode::post && !words_.number) {
    for (auto i : slots)
      snap.words.try_emplace((*window)[i]->text());
    return;
  }
  if (!Open()) {
    snapshot_.reset();
    return;
  }
  struct Entry {
    an<Candidate> cand;
    int full;
    int shorter;
    bool classifier;
  };
  vector<Entry> entries;
  entries.reserve(slots.size());
  bool weighted = words_.number;
  {
    std::lock_guard<std::mutex> lock(store_->mutex);
    BindReads();
    snap.revision = store_->revision;
    for (auto i : slots) {
      auto cand = (*window)[i];
      auto word = cand->text();
      auto [at, inserted] = snap.words.try_emplace(word);
      auto& score = at->second;
      if (inserted) {
        score = store_->GetScore(reads_, word, slots.size() > 1);
        if (score.full > 0)
          ++snap.known;
      }
      weighted |= score.full > 0 || score.shorter > 0;
      entries.push_back({std::move(cand), score.full, score.shorter,
                         words_.number && classifiers_.count(word) != 0});
    }
  }
  if (!weighted || slots.size() == 1)
    return;
  std::stable_sort(entries.begin(), entries.end(),
                   [](const Entry& a, const Entry& b) {
                     return std::tie(a.classifier, a.full, a.shorter) >
                            std::tie(b.classifier, b.full, b.shorter);
                   });
  for (size_t i = 0; i < slots.size(); ++i)
    (*window)[slots[i]] = std::move(entries[i].cand);
  snap.front = (*window)[slots.front()]->text();
}
an<Translation> Session::FilterCandidates(an<Translation> input) {
  if (!input || mode_ == Mode::off)
    return input;
  auto* ctx = engine_->context();
  auto& code = ctx->input();
  bool flip = fallback_ && !code.empty() && reverted_ == code;
  static const vector<string> excluded = {
      "number",  "unicode",      "punct",           "calculator",
      "shijian", "super_symbol", "wanxiang_reverse"};
  if (code.empty() || (Prefix().empty() && !flip) ||
      (!ctx->composition().empty() &&
       ctx->composition().back().HasAnyTagIn(excluded))) {
    snapshot_.reset();
    return input;
  }
  const size_t limit = flip ? 2 : kWindow;
  CandidateList window;
  while (!input->exhausted() && window.size() < limit) {
    auto cand = input->Peek();
    if (!cand)
      break;
    window.push_back(std::move(cand));
    input->Next();
  }
  if (flip) {
    snapshot_.reset();
    if (window.size() == 2 && Eligible(window[0]) && Eligible(window[1]) &&
        window[0]->end() == window[1]->end())
      std::swap(window[0], window[1]);
  } else
    Rank(&window, code.size());
  return New<RankedTranslation>(std::move(window), std::move(input));
}
}  // namespace rime::user_predict
