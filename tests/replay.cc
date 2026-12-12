// Exercise the same public Rime API that a frontend calls. Each test supplies
// an isolated user directory and the name of the plugin built into librime.
#include <rime_api.h>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
  if (argc != 5)
    return 2;
  auto* api = rime_get_api();
  RIME_STRUCT(RimeTraits, traits);
  const char* modules[] = {"default", "deployer", argv[3], nullptr};
  traits.shared_data_dir = argv[1];
  traits.user_data_dir = argv[2];
  traits.distribution_code_name = argv[4];
  traits.app_name = "rime.plugin_replay";
  traits.modules = modules;
  traits.min_log_level = 2;
  api->setup(&traits);
  api->initialize(&traits);
  if (!api->run_task("installation_update"))
    return 3;
  std::vector<RimeSessionId> sessions{api->create_session()};
  auto id = sessions.front();
  if (!id)
    return 3;
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream cmd(line);
    std::string op, arg;
    cmd >> op >> arg;
    int ok = 1;
    if (op == "type") {
      for (unsigned char c : arg)
        ok &= api->process_key(id, c, 0);
    } else if (op == "pick") {
      RIME_STRUCT(RimeContext, menu);
      if (!api->get_context(id, &menu))
        return 4;
      int index = -1;
      for (int i = 0; i < menu.menu.num_candidates; ++i)
        if (arg == menu.menu.candidates[i].text) {
          index = i;
          break;
        }
      api->free_context(&menu);
      if (index < 0) {
        std::cerr << "Missing candidate: " << arg << '\n';
        return 5;
      }
      ok = api->select_candidate_on_current_page(id, index);
    } else if (op == "key") {
      int mods = 0;
      cmd >> mods;
      ok = api->process_key(id, std::stoi(arg), mods);
    } else if (op == "delete")
      ok = api->delete_candidate_on_current_page(id, std::stoi(arg));
    else if (op == "next")
      ok = api->change_page(id, false);
    else if (op == "new") {
      id = api->create_session();
      sessions.push_back(id);
    } else if (op == "use")
      id = sessions.at(std::stoul(arg));
    else if (op == "sync") {
      ok = api->sync_user_data();
      api->join_maintenance_thread();
      id = api->create_session();
      sessions = {id};
    } else if (op == "get") {
    } else
      return 6;
    RIME_STRUCT(RimeContext, ctx);
    if (!id || !api->get_context(id, &ctx))
      return 7;
    RIME_STRUCT(RimeCommit, commit);
    std::string text;
    if (api->get_commit(id, &commit)) {
      text = commit.text;
      api->free_commit(&commit);
    }
    std::cout << line << '\t' << ok << '\t' << api->get_input(id) << '\t'
              << text << '\t';
    for (int i = 0; i < ctx.menu.num_candidates; ++i) {
      if (i)
        std::cout << '|';
      std::cout << ctx.menu.candidates[i].text;
    }
    std::cout << '\n';
    api->free_context(&ctx);
  }
  for (auto session : sessions)
    api->destroy_session(session);
  api->finalize();
}
