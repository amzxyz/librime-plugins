// Native port of user_predict.lua. See LICENSE and NOTICE.
#include <rime/registry.h>
#include <rime_api.h>

#include "predict_session.h"

static void rime_user_predict_initialize() {
  using namespace rime;
  using namespace rime::user_predict;
  auto& registry = Registry::instance();
  registry.Register("user_predictor", new Component<Predictor>);
  registry.Register("user_predict_translator",
                    new Component<PredictionTranslator>);
  registry.Register("user_predict_filter", new Component<PredictionFilter>);
}
static void rime_user_predict_finalize() {}
RIME_REGISTER_MODULE(user_predict)
