#pragma once

// Copyright 2026 Can Joshua Lehmann
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "x86gen.hpp"

namespace metajit {
  inline ReentryClosures clone_with_savepoints(Section* section,
                                               const ReentryClosures& exits,
                                               Section* cloned) {
    Clone clone(section, cloned);
    ReentryClosures cloned_exits = exits.to_cloned(clone);
    Builder builder(cloned);
    for (Block* block : *cloned) {
      for (Inst* inst : *block) {
        if (cloned_exits.has(inst)) {
          ReentryClosures::Closure& closure = cloned_exits.at(inst);
          if (closure.reuse) {
            continue;
          }
          builder.move_before(block, inst);
          SavepointInst* savepoint = builder.build_savepoint(closure.live.size(), closure.id);
          for (size_t it = 0; it < closure.live.size(); it++) {
            savepoint->set_arg(it, closure.live[it]);
          }
        }
      }
    }
    cloned->autoname();
    return cloned_exits;
  }
}
