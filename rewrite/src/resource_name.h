// Copyright RIME Developers. Distributed under the BSD License.
#pragma once

#include <rime/config.h>
#include <rime/ticket.h>
#include "resource_path.h"

namespace rime::rewrite {
inline Ticket RewriteTicket(Ticket ticket) {
  if (ticket.name_space.empty() || ticket.name_space == "filter")
    ticket.name_space = "rewriter";
  return ticket;
}

inline bool GetResourceName(Config* config,
                            const string& schema,
                            const string& section,
                            string* name) {
  if (!safe_path::ValidRelativeName(schema, false) ||
      !safe_path::ValidRelativeName(section, false))
    return false;
  if (!config->GetItem(section + "/resource")) {
    *name = schema + "." + section;
    return true;
  }
  return config->GetString(section + "/resource", name) &&
         safe_path::ValidRelativeName(*name, false);
}
}  // namespace rime::rewrite
