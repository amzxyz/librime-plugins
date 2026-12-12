// Native port of user_predict.lua. See LICENSE and NOTICE.
#pragma once

#include <rime/filter.h>
#include <rime/processor.h>
#include <rime/translator.h>
#include <chrono>
#include "predict_history.h"

namespace rime::user_predict {
class Session {
 public:
  static an<Session> Attach(Engine* engine);
  static an<Session> Find(Engine* engine);
  ProcessResult Process(const KeyEvent& key);
  an<Translation> Translate(const string& input, const Segment& segment) const;
  an<Translation> FilterCandidates(an<Translation> input);

 private:
  explicit Session(Engine* engine);
  enum class Mode { off, reorder, post };
  using Clock = std::chrono::steady_clock;
  struct ContextWords {
    string last, full, shorter, verse;
    size_t last_length = 0;
    Clock::time_point time{};
    bool number = false;
  };
  struct Undo {
    ContextWords words;
    vector<Change> changes;
  };
  struct Snapshot {
    string prefix, front;
    std::unordered_map<string, Score> words;
    uint64_t revision = 0;
    size_t known = 0;
  };
  struct Request {
    string text, fallback;
    int depth;
  };
  bool Open();
  bool Expired() const;
  void Reset();
  void ClearPanel();
  void UpdateMode();
  void Commit(const string& word, Context* ctx);
  void Update(Context* ctx);
  void Delete(Context* ctx);
  void UndoCommit();
  bool CanLearn(const string& word) const;
  bool EndsInParticle() const;
  void ReadDirectSymbol(Context* ctx);
  void Learn(const string& word, bool selected, bool first);
  void LearnSentence(const vector<string>& parts);
  void Advance(const string& word, size_t length);
  void Rank(CandidateList* window, size_t end);
  const string& Prefix() const;
  const string& Shorter() const;
  void BindReads();

  Engine* engine_;
  Mode mode_ = Mode::off;
  string db_name_ = "predict";
  size_t max_context_length_ = 8;
  int timeout_ = 5000, limit_ = 5, rounds_ = 3;
  bool fallback_ = false, mobile_ = false, mobile_space_ = true, t9_ = false;
  set<string> classifiers_, terminal_symbols_, terminal_particles_;
  ContextWords words_;
  std::optional<Undo> undo_;
  std::optional<Snapshot> snapshot_;
  std::optional<Request> request_;
  vector<Choice> panel_;
  int depth_ = 0;
  string reverted_;
  bool backspacing_ = false, refresh_ = false;
  an<History> store_;
  Reads reads_;
  boost::signals2::scoped_connection commit_, update_, delete_, option_,
      unhandled_;
};

class Predictor : public Processor {
 public:
  explicit Predictor(const Ticket& t)
      : Processor(t), state_(Session::Attach(t.engine)) {}
  ProcessResult ProcessKeyEvent(const KeyEvent& key) override {
    return state_->Process(key);
  }

 private:
  an<Session> state_;
};
class PredictionTranslator : public Translator {
 public:
  explicit PredictionTranslator(const Ticket& t)
      : Translator(t), state_(Session::Find(t.engine)) {}
  an<Translation> Query(const string& input, const Segment& segment) override {
    return state_ ? state_->Translate(input, segment) : nullptr;
  }

 private:
  an<Session> state_;
};
class PredictionFilter : public Filter {
 public:
  explicit PredictionFilter(const Ticket& t)
      : Filter(t), state_(Session::Find(t.engine)) {}
  an<Translation> Apply(an<Translation> input, CandidateList*) override {
    return state_ ? state_->FilterCandidates(std::move(input)) : input;
  }

 private:
  an<Session> state_;
};
}  // namespace rime::user_predict
