// Copyright RIME Developers. Distributed under the BSD License.
#pragma once

#include <rime/config.h>
#include <rime/deployer.h>

#include "rewrite_store.h"

namespace rime::rewrite {
class RewriteCompiler {
 public:
  struct SourceFile {
    string declared_name;
    path resolved_path;
  };
  struct Stage {
    string name;
    string key_xlit;
    vector<SourceFile> files;
  };
  struct Spec {
    string name;
    vector<Stage> stages;
    vector<RewriteStageId> ids;
    uint64_t estimated_memory = 0;
  };
  explicit RewriteCompiler(Deployer* deployer) : deployer_(deployer) {}
  bool ReadSpecs(Config* config, const string& schema_id, vector<Spec>* specs);
  static bool Compile(const Spec& spec, const path& staging);

 private:
  struct CachedStage {
    RewriteStageId id;
    uint64_t source_bytes = 0;
  };
  Deployer* deployer_;
  map<pair<string, vector<path>>, CachedStage> stage_cache_;
};
}  // namespace rime::rewrite
