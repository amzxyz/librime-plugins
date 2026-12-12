// Copyright RIME Developers. Distributed under the BSD License.
#include <rime/registry.h>
#include <rime_api.h>

#include "rewrite_deployment.h"
#include "rewriter.h"

static void rime_rewrite_initialize() {
  using namespace rime;
  Registry::instance().Register("rewriter", new rewrite::RewriterComponent);
  rewrite::RegisterDeployment();
}

static void rime_rewrite_finalize() {}

RIME_REGISTER_MODULE(rewrite)
