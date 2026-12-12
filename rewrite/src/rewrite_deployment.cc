// Copyright RIME Developers. Distributed under the BSD License.
#include "rewrite_deployment.h"

#include <rime/lever/schema_deployment.h>

#include "rewrite_compiler.h"

namespace rime::rewrite {
namespace {
class Deployment : public SchemaDeploymentPlugin {
 public:
  explicit Deployment(Deployer* deployer) : deployer_(deployer) {}

  bool AddCompileUnits(const set<string>& schemas,
                       CompileGraph* graph) override {
    auto* config_factory = Config::Require("schema");
    if (!config_factory)
      return false;
    RewriteCompiler compiler(deployer_);
    map<string, RewriteCompiler::Spec> resources;
    for (const auto& id : schemas) {
      the<Config> config(config_factory->Create(id));
      vector<RewriteCompiler::Spec> specs;
      if (!config || !compiler.ReadSpecs(config.get(), id, &specs))
        return false;
      for (auto& spec : specs) {
        const auto found = resources.find(spec.name);
        if (found == resources.end()) {
          resources.try_emplace(spec.name, std::move(spec));
        } else if (found->second.ids != spec.ids) {
          LOG(ERROR) << "Conflicting definitions of rewrite resource '"
                     << spec.name << "' in this deployment (schema '" << id
                     << "').";
          return false;
        }
      }
    }
    for (auto& entry : resources) {
      const auto& name = entry.first;
      outputs_.insert(RewriteStore::FileName(name));
      auto bytes = entry.second.estimated_memory;
      CompileUnit unit(
          "rewrite/" + name, bytes,
          [spec = std::move(entry.second), staging = deployer_->staging_dir] {
            return RewriteCompiler::Compile(spec, staging);
          });
      unit.AddOutput(name + ".rewrite");
      if (!graph->AddUnit(std::move(unit)))
        return false;
    }
    RewriteResource::ReleaseForDeployment(deployer_->staging_dir, outputs_);
    return true;
  }

  void Finish(const set<string>&, bool) override {
    RewriteResource::ReleaseForDeployment(deployer_->staging_dir, outputs_);
  }

 private:
  Deployer* deployer_;
  set<string> outputs_;
};
}  // namespace

void RegisterDeployment() {
  SchemaDeploymentPlugin::Register("rewrite", new Component<Deployment>);
}
}  // namespace rime::rewrite
