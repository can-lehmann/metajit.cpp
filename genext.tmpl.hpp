#pragma once

// Copyright 2025 Can Joshua Lehmann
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

#include <cstddef>
#include <cstdlib>
#include <utility>

#include "jitir.hpp"

namespace metajit {
  class RecordTape: public Pass<RecordTape> {
  public:
    struct Config {
      // realloc(x: Ptr, capacity: Int64, new_capacity: Int64): Ptr
      Value* realloc = nullptr;
      std::set<AliasingGroup> groups;
      size_t min_align = 1;

      void add_all_groups(Section* section) {
        for (Block* block : *section) {
          for (Inst* inst : *block) {
            if (dynmatch(LoadInst, load, inst)) {
              if (!load->flags().has(LoadFlags::Pure)) {
                groups.insert(load->aliasing());
              }
            } else if (dynmatch(StoreInst, store, inst)) {
              groups.insert(store->aliasing());
            } else if (dynmatch(CondLoadInst, load, inst)) {
              if (!load->flags().has(LoadFlags::Pure)) {
                groups.insert(load->aliasing());
              }
            } else if (dynmatch(CondStoreInst, store, inst)) {
              groups.insert(store->aliasing());
            } else if (dynmatch(CallInst, call, inst); call && call->callee() == Intrinsic::write_closure) {
              groups.insert(call->aliasing());
            }
          }
        }
      }

      void remove_allocas(Section* section) {
        if (groups.empty() || (groups.size() == 1 && has(0))) {
          return;
        }
        assert(section->ordering() >= BlockOrdering::Dominator);
        section->autoname();

        struct AllocaInfo {
          bool eligible = true;
          std::optional<AliasingGroup> group;
        };

        NameMap<AllocaInst*> provenance(section);
        std::unordered_map<AllocaInst*, AllocaInfo> allocas;
        std::unordered_map<AliasingGroup, AllocaInst*> confined;

        auto prov_at = [&](Value* value) -> AllocaInst* {
          if (value->is_named()) {
            return provenance[(NamedValue*) value];
          }
          return nullptr;
        };

        auto access = [&](AliasingGroup group, AllocaInst* alloca) {
          if (alloca) {
            AllocaInfo& info = allocas.at(alloca);
            if (!info.group) {
              info.group = group;
            } else if (*info.group != group) {
              info.eligible = false;
            }
          }
          if (group != 0 && has(group)) {
            auto [it, inserted] = confined.try_emplace(group, alloca);
            if (!inserted && it->second != alloca) {
              it->second = nullptr;
            }
          }
        };

        auto disqualify = [&](Value* value) {
          if (AllocaInst* alloca = prov_at(value)) {
            allocas.at(alloca).eligible = false;
          }
        };

        for (Block* block : *section) {
          for (Inst* inst : *block) {
            if (dynmatch(AllocaInst, alloca, inst)) {
              allocas.try_emplace(alloca);
              provenance[alloca] = alloca;
            } else if (dynmatch(StoreInst, store, inst)) {
              access(store->aliasing(), prov_at(store->ptr()));
              disqualify(store->value());
            } else if (dynmatch(LoadInst, load, inst)) {
              access(load->aliasing(), prov_at(load->ptr()));
            } else if (dynmatch(CondStoreInst, store, inst)) {
              access(store->aliasing(), prov_at(store->ptr()));
              disqualify(store->value());
            } else if (dynmatch(CondLoadInst, load, inst)) {
              access(load->aliasing(), prov_at(load->ptr()));
            } else if (dynmatch(AddPtrInst, add_ptr, inst)) {
              provenance[add_ptr] = prov_at(add_ptr->arg(0));
              disqualify(add_ptr->arg(1));
            } else if (dynmatch(CallInst, call, inst)) {
              if (call->callee() == Intrinsic::memset || call->callee() == Intrinsic::write_closure) {
                access(call->aliasing(), prov_at(call->arg(1)));
                for (size_t i = 2; i < call->arg_count(); i++) {
                  disqualify(call->arg(i));
                }
              } else {
                access(call->aliasing(), nullptr);
                disqualify(call->callee());
                if (!call->flags().has(CallFlags::NoEscape) || !call->flags().has(CallFlags::ArgsReadOnly)) {
                  for (size_t i = 1; i < call->arg_count(); i++) {
                    disqualify(call->arg(i));
                  }
                }
              }
            } else if (!dynamic_cast<MetadataInst*>(inst)) {
              for (Value* arg : inst->args()) {
                disqualify(arg);
              }
            }
          }
        }

        for (auto [group, alloca] : confined) {
          if (alloca && allocas.at(alloca).eligible) {
            groups.erase(group);
          }
        }
      }

      bool has(AliasingGroup group) const {
        return groups.find(group) != groups.end();
      }
    };

    struct Tape {
      void* data = nullptr;
      int64_t size = 0;
      int64_t capacity = 0;

      Tape() = default;

      explicit Tape(int64_t _capacity): capacity(_capacity) {
        constexpr size_t alignment = alignof(std::max_align_t);
        assert(capacity >= 16 && capacity % alignment == 0);
        data = std::aligned_alloc(alignment, capacity);
      }

      ~Tape() { std::free(data); }

      Tape(const Tape&) = delete;
      Tape& operator=(const Tape&) = delete;

      Tape(Tape&& other) noexcept:
        data(std::exchange(other.data, nullptr)),
        size(std::exchange(other.size, 0)),
        capacity(std::exchange(other.capacity, 0)) {}

      void clear() { size = 0; }
    };

    static void* realloc(void* ptr, int64_t capacity, int64_t new_capacity) {
      assert(new_capacity > capacity);
      void* new_ptr = std::aligned_alloc(alignof(std::max_align_t), new_capacity);
      std::copy((char*)ptr, (char*)ptr + capacity, (char*)new_ptr);
      std::free(ptr);
      return new_ptr;
    }
  private:
    Section* _section;
    Builder _builder;
    Config _config;

    static Value* align_to(Builder& builder, Value* value, size_t align) {
      Value* int_value = value;
      if (int_value->type() == Type::Ptr) {
        int_value = builder.fold_ptr_to_int(value, Type::Int64);
      }
      Value* align_const = builder.build_const(int_value->type(), align);
      Value* current = builder.fold_mod_u(int_value, align_const);
      Value* zero = builder.build_const(int_value->type(), 0);
      Value* align_offset = builder.fold_select(
        builder.build_eq(current, zero),
        zero,
        builder.fold_sub(align_const, current)
      );
      if (value->type() == Type::Ptr) {
        return builder.fold_add_ptr(value, align_offset);
      } else {
        return builder.fold_add(value, align_offset);
      }
    }

    // The tape pointer points to a struct Tape
    void build_tape_store(Value* tape_ptr, Value* value, Block* join_block) {
      size_t load_size = std::max(_config.min_align, type_size(value->type()));

      Value* size = _builder.build_load(tape_ptr, Type::Int64, LoadFlags::None, AliasingGroup(0), offsetof(Tape, size));
      Value* capacity = _builder.build_load(tape_ptr, Type::Int64, LoadFlags::None, AliasingGroup(0), offsetof(Tape, capacity));

      Value* offset = size;
      if (load_size > 1 && load_size > _config.min_align) {
        offset = align_to(_builder, offset, load_size);
      }
      Value* new_size = _builder.fold_add(offset, _builder.build_const(Type::Int64, load_size));
      Value* needs_realloc = _builder.fold_gt_u(new_size, capacity);

      Block* realloc_block = _builder.build_block_after(_builder.block());

      _builder.build_branch(needs_realloc, realloc_block, join_block);

      _builder.move_to_end(realloc_block);
      Value* old_data = _builder.build_load(tape_ptr, Type::Ptr, LoadFlags::None, AliasingGroup(0), offsetof(Tape, data));
      Value* new_capacity = _builder.fold_add(capacity, capacity);
      Value* new_data = _builder.build_call(_config.realloc, Type::Ptr, {old_data, capacity, new_capacity});
      _builder.build_store(tape_ptr, new_data, AliasingGroup(0), offsetof(Tape, data));
      _builder.build_store(tape_ptr, new_capacity, AliasingGroup(0), offsetof(Tape, capacity));
      _builder.build_jump(join_block);

      _builder.move_to_end(join_block);

      Value* data = _builder.build_load(tape_ptr, Type::Ptr, LoadFlags::None, AliasingGroup(0), offsetof(Tape, data));
      Value* ptr = _builder.fold_add_ptr(data, offset);
      _builder.build_store(ptr, value, AliasingGroup(0), 0);

      _builder.build_store(tape_ptr, new_size, AliasingGroup(0), offsetof(Tape, size));
    }

  public:
    RecordTape(Section* section, Config config):
        Pass(section),
        _section(section),
        _builder(section),
        _config(config) {

      assert(_config.min_align <= 16);
      if (!_config.realloc) {
        _config.realloc = _builder.build_const(Type::Ptr, reinterpret_cast<uintptr_t>(&RecordTape::realloc));
      }
      Arg* tape_ptr = _builder.alloc_arg(Type::Ptr, _section->entry()->args().size());
      _builder.add_args_to_block(_section->entry(), {tape_ptr});

      for (Block* block = _section->entry(); block; block = block->next()) {
        for (Inst* inst = *block->begin(); inst;) {
          Inst* next = inst->next();
          dynmatch(LoadInst, load, inst);
          dynmatch(CondLoadInst, cond_load, inst);
          if ((load && _config.has(load->aliasing())) ||
              (cond_load && _config.has(cond_load->aliasing()))) {
            Block* join_block = _builder.build_block_after(block);
            Inst* last = block->terminator();
            block->remove(next, last);
            _builder.move_to_end(block);
            if (cond_load) {
              build_tape_store(tape_ptr, _builder.build_freeze(cond_load), join_block);
            } else {
              build_tape_store(tape_ptr, load, join_block);
            }
            join_block->add(next, last);
            block = join_block;
          }
          inst = next;
        }
      }
    }

    static Value* build_tape_advance(Builder& builder, Value* tape_ptr, size_t min_align, Type type) {
      size_t load_size = std::max(min_align, type_size(type));
      Value* ptr = builder.build_load(tape_ptr, Type::Ptr, LoadFlags::None, AliasingGroup(0), 0);
      Value* size = builder.build_const(Type::Int64, load_size);
      if (load_size > 1 && load_size > min_align) {
        ptr = align_to(builder, ptr, load_size);
      }
      Value* aligned_ptr = ptr;
      ptr = builder.fold_add_ptr(ptr, size);
      builder.build_store(tape_ptr, ptr, AliasingGroup(0), 0);
      return aligned_ptr;
    }
  };

  // Codegen for the generating extension uses topological sorting.
  // Cycles are broken by selecting an overapproximation.
  // This is implemented using action groups where only one action of
  // each group needs to be executed. Actions within groups are prioritized
  // based on how much they overapproximate.
  // We need to ensure that it is always possible to select an action from
  // each group such that an acyclic execution order exists.

  /* ${genext_symbols} */

  struct ActionGroup;

  struct Action {
    std::string name;
    size_t priority = 0;
    std::function<void()> func;
    ActionGroup* group = nullptr;
    
    std::optional<size_t> executed;

    Action(const std::string& _name,
            size_t _priority,
            const std::function<void()>& _func,
            ActionGroup* _group):
      name(_name), priority(_priority), func(_func), group(_group) {}
  };

  struct ActionGroup {
    std::string name;
    std::vector<Action*> actions;
    
    // Actions that depend on this group
    std::vector<Action*> outgoing;
    std::vector<Action*> optional_outgoing;

    std::optional<size_t> executed;

    ActionGroup() {}
    ActionGroup(const std::string& _name): name(_name) {}

    ActionGroup(const ActionGroup&) = delete;
    ActionGroup& operator=(const ActionGroup&) = delete;

    ~ActionGroup() {
      for (Action* action : actions) {
        delete action;
      }
    }

    Action* add(const std::string& name,
                size_t priority,
                const std::vector<ActionGroup*>& dependencies,
                const std::vector<ActionGroup*>& optional_dependencies,
                std::function<void()> func) {
      
      Action* action = new Action(name, priority, func, this);
      actions.push_back(action);
      for (ActionGroup* group : dependencies) {
        if (group) {
          group->outgoing.push_back(action);
        }
      }
      for (ActionGroup* group : optional_dependencies) {
        if (group) {
          group->optional_outgoing.push_back(action);
        }
      }
      return action;
    }
  };

  class ActionQueue {
  private:
    std::vector<ActionGroup*> _groups;
  public:
    ActionQueue() {}
    ActionQueue(const ActionQueue&) = delete;
    ActionQueue& operator=(const ActionQueue&) = delete;

    ~ActionQueue() {
      for (ActionGroup* group : _groups) {
        delete group;
      }
    }

    ActionGroup* add(const std::string& name = "") {
      ActionGroup* group = new ActionGroup(name);
      _groups.push_back(group);
      return group;
    }

  private:
    void write_escaped(std::ostream& stream, const std::string& str) {
      for (char chr : str) {
        switch (chr) {
          case '\n': stream << "\\n"; break;
          case '\r': stream << "\\r"; break;
          case '\t': stream << "\\t"; break;
          case '"': stream << "\\\""; break;
          case '\\': stream << "\\\\"; break;
          case '{': stream << "\\{"; break;
          case '}': stream << "\\}"; break;
          case '<': stream << "\\<"; break;
          case '>': stream << "\\>"; break;
          case '|': stream << "\\|"; break;
          default:
            stream << chr;
        }
      }
    }
  public:
    void write_dot(std::ostream& stream) {
      stream << "digraph {\n";

      size_t id = 0;
      std::unordered_map<ActionGroup*, size_t> ids;
      std::unordered_map<Action*, size_t> action_indices;
      for (ActionGroup* group : _groups) {
        stream << "group" << id << " [shape=record, label=\"{";
        if (group->name.empty()) {
          stream << "(unnamed)";
        } else {
          write_escaped(stream, group->name);
        }
        for (size_t it = 0; it < group->actions.size(); it++) {
          stream << "|";
          Action* action = group->actions[it];
          stream << "<a" << it << "> ";
          std::string label = action->name;
          if (action->executed.has_value()) {
            label += "\n(executed at " + std::to_string(action->executed.value()) + ")";
          }
          write_escaped(stream, label);
          action_indices[action] = it;
        }
        stream << "}\"];\n";
        ids[group] = id;
        id++;
      }

      for (ActionGroup* group : _groups) {
        for (Action* action : group->outgoing) {
          stream << "group" << ids[group];
          stream << " -> group" << ids[action->group];
          //stream << ":a" << action_indices[action];
          stream << ";\n";
          if (action->executed.has_value() && group->executed.has_value()) {
            assert(action->executed.value() >= group->executed.value());
          }
        }

        for (Action* action : group->optional_outgoing) {
          stream << "group" << ids[group];
          stream << " -> group" << ids[action->group];
          //stream << ":a" << action_indices[action];
          stream << " [style=dashed";
          if (action->executed.has_value() && group->executed.has_value()) {
            if (action->executed.value() < group->executed.value()) {
              stream << ", color=red, weight=0, constraint=false";
            } else {
              stream << ", color=green";
            }
          }
          stream << "];\n";
        }
      }

      stream << "}\n";
    }

    void save_dot(const std::string& path) {
      std::ofstream file(path);
      assert(file.is_open());
      write_dot(file);
    }

    void run() {
      std::unordered_map<Action*, size_t> incoming;
      std::unordered_map<Action*, size_t> optional_incoming;
      std::unordered_map<Action*, size_t> fulfilled_optional;
      for (ActionGroup* group : _groups) {
        for (Action* action : group->outgoing) {
          incoming[action]++;
        }
        for (Action* action : group->optional_outgoing) {
          optional_incoming[action]++;
        }
      }

      struct Entry {
        Action* action;
        double optional_fraction;

        Entry(Action* _action,
              size_t fulfilled_optional,
              size_t optional_incoming):
            action(_action) {
          if (optional_incoming == 0) {
            optional_fraction = 1.0;
          } else {
            optional_fraction = (double)fulfilled_optional / (double)optional_incoming;
          }
        }
        
        bool operator<(const Entry& other) const {
          if ((optional_fraction == 1.0) != (other.optional_fraction == 1.0)) {
            return optional_fraction < other.optional_fraction;
          }
          return action->priority < other.action->priority;
        }
      };

      std::priority_queue<Entry> queue;

      #define push_action(action) \
        queue.push(Entry(action, fulfilled_optional[action], optional_incoming[action]));
      
      for (ActionGroup* group : _groups) {
        for (Action* action : group->actions) {
          if (incoming[action] == 0) {
            push_action(action);
          }
        }
      }

      size_t step = 0;
      while (!queue.empty()) {
        Action* action = queue.top().action;
        queue.pop();
        if (action->group->executed) {
          continue;
        }
        action->func();
        action->executed = step;
        action->group->executed = step;
        step++;

        for (Action* next : action->group->optional_outgoing) {
          if (!next->group->executed.has_value()) {
            fulfilled_optional[next]++;
            if (incoming[next] == 0) {
              push_action(next);
            } 
          }
        }

        for (Action* next : action->group->outgoing) {
          if (!next->group->executed.has_value()) {
            incoming[next]--;
            if (incoming[next] == 0) {
              push_action(next);
            }
          }
        }
      }

      #undef push_action

      for (ActionGroup* group : _groups) {
        assert(group->executed.has_value());
      }
    }
  };

  class TraceCapabilities {
  private:
    Section* _section;
    BindingTimeGroups& _binding_time_groups;
    NameMap<bool> _can_trace_inst;
    NameMap<bool> _can_trace_const;

    bool _changed = false;

    void used_by(NamedValue* value, NamedValue* by) {
      bool was_inst = _can_trace_inst.at(value);
      bool was_const = _can_trace_const.at(value);
      if (_can_trace_inst.at(by)) {
        if (_binding_time_groups.at(by) != _binding_time_groups.at(value) ||
            (is_int_or_bool(value->type()) && !is_int_or_bool(by->type()))) {
          _can_trace_const[value] = true;
        }
        if (!_binding_time_groups.is_static(value) ||
            !is_int_or_bool(value->type())) {
          _can_trace_inst[value] = true;
        }
      }

      // Args cannot generate new constants, so all arguments need to be const traceable
      if (dynmatch(Arg, arg, by)) {
        if (_can_trace_const.at(by)) {
          _can_trace_const[value] = true;
        }
      }

      if (dynamic_cast<PromoteInst*>(by) ||
          (dynamic_cast<AssumeConstInst*>(by) && !is_int_or_bool(value->type()))) {
        _can_trace_inst[value] = true;
        _can_trace_const[value] = true;
      }
      _changed |= was_inst != _can_trace_inst.at(value) || was_const != _can_trace_const.at(value);
    }
  public:
    TraceCapabilities(Section* section, BindingTimeGroups& constness,
                       const ReentryClosures* reentry_closures = nullptr):
        _section(section),
        _binding_time_groups(constness),
        _can_trace_inst(section),
        _can_trace_const(section) {

      assert(_section->ordering() >= BlockOrdering::Dominator);

      if (reentry_closures) {
        for (Block* block : *section) {
          for (Arg* arg : block->args()) {
            if (reentry_closures->is_captured(arg)) {
              _can_trace_inst[arg] = true;
              _can_trace_const[arg] = true;
            }
          }
        }
      }

      do {
        _changed = false;
        for (Block* block : section->rev_range()) {
          for (Inst* inst : block->rev_range()) {
            if (inst->has_side_effect() ||
                inst->is_terminator() ||
                dynamic_cast<PromoteInst*>(inst) ||
                dynamic_cast<AssumeConstInst*>(inst) ||
                dynamic_cast<CommentInst*>(inst) ||
                dynamic_cast<MetadataInst*>(inst) ||
                (reentry_closures && reentry_closures->is_captured(inst))) {
              _can_trace_inst[inst] = true;
              _can_trace_const[inst] = true;
            }

            if (dynmatch(JumpInst, jump, inst)) {
              // Jump arguments are passed to block arguments
              for (Arg* block_arg : jump->block()->args()) {
                Value* arg = jump->arg(block_arg->index());
                if (arg->is_named()) {
                  used_by((NamedValue*) arg, block_arg);
                }
              }
            } else {
              for (Value* arg : inst->args()) {
                if (arg->is_named()) {
                  used_by((NamedValue*) arg, inst);
                }
              }
            }
          }
        }
      } while (_changed && section->ordering() < BlockOrdering::Topological);
    }

    bool can_trace_const(NamedValue* value) const {
      return _can_trace_const[value];
    }

    bool can_trace_inst(NamedValue* value) const {
      return _can_trace_inst[value];
    }

    bool any(NamedValue* value) const {
      return can_trace_const(value) || can_trace_inst(value);
    }

    size_t count_trace_const() const {
      size_t count = 0;
      for (size_t name = 0; name < _section->name_count(); name++) {
        if (_can_trace_const.at_name(name)) {
          count++;
        }
      }
      return count;
    }

    size_t count_trace_inst() const {
      size_t count = 0;
      for (size_t name = 0; name < _section->name_count(); name++) {
        if (_can_trace_inst.at_name(name)) {
          count++;
        }
      }
      return count;
    }

    void write(std::ostream& stream) {
      InfoWriter info_writer([&](std::ostream& stream, Inst* inst) {
        if (can_trace_const(inst)) {
          stream << "trace_const ";
        }
        if (can_trace_inst(inst)) {
          stream << "trace_inst ";
        }
        stream << "group=" << _binding_time_groups.at(inst);
      });
      _section->write(stream, &info_writer);
    }
  };

  /* ${build_build_inst} */

  class CreateGenExt: public Pass<CreateGenExt> {
  public:
    struct Config {
      std::optional<RecordTape::Config> record;
      bool comments;

      constexpr Config():
        record(),
        comments(false) {}
    };
  private:
    Section* _section;
    Section* _genext_section;
    ReentryClosures* _reentry_closures;
    Config _config;

    Builder _builder;

    Uses _uses;
    BindingTimeGroups _binding_time_groups;
    TraceCapabilities _trace_capabilities;

    NameMap<Value*> _is_const;
    NameMap<Value*> _is_used;
    NameMap<Value*> _built;
    NameMap<Value*> _values;
    BlockMap<Block*> _blocks;
    Value* _jitir_builder = nullptr;
    Value* _tape_ptr = nullptr;
    Value* _reentry_fn = nullptr;

    GenExtSymbols _syms;
    Const* _false_const = nullptr;
    Const* _true_const = nullptr;

    Value* emit_arg(Value* value) {
      if (dynmatch(Const, constant, value)) {
        return _builder.build_const(constant->type(), constant->value());
      } else if (dynmatch(Poison, poison, value)) {
        return _builder.build_poison(poison->type());
      } else if (dynmatch(Intrinsic, intrinsic, value)) {
        return intrinsic;
      } else if (value->is_named()) {
        return _values.at((NamedValue*) value);
      } else {
        assert(false && "Unknown value");
        return nullptr;
      }
    }

    Value* emit_branch(Value* cond,
                       Type type,
                       const std::function<Value*()>& emit_then,
                       const std::function<Value*()>& emit_else) {
      if (dynmatch(Const, constant, cond)) {
        if (constant->value()) {
          return emit_then();
        } else {
          return emit_else();
        }
      }
      Block* then_block = _builder.build_block_after(_builder.block());
      Block* else_block = _builder.build_block_after(then_block);
      Block* cont_block = _builder.build_block_after(else_block, {type});

      _builder.build_branch(cond, then_block, else_block);

      _builder.move_to_end(then_block);
      Value* then_value = emit_then();
      _builder.build_jump(cont_block, {then_value});

      _builder.move_to_end(else_block);
      Value* else_value = emit_else();
      _builder.build_jump(cont_block, {else_value});

      _builder.move_to_end(cont_block);
      return cont_block->args().at(0);
    }


    void emit_branch(Value* cond,
                     const std::function<void()>& emit_then,
                     const std::function<void()>& emit_else) {
      if (dynmatch(Const, constant, cond)) {
        if (constant->value()) {
          emit_then();
        } else {
          emit_else();
        }
        return;
      }
      Block* then_block = _builder.build_block_after(_builder.block());
      Block* else_block = _builder.build_block_after(then_block);
      Block* cont_block = _builder.build_block_after(else_block);

      _builder.build_branch(cond, then_block, else_block);

      _builder.move_to_end(then_block);
      emit_then();
      _builder.build_jump(cont_block);

      _builder.move_to_end(else_block);
      emit_else();
      _builder.build_jump(cont_block);

      _builder.move_to_end(cont_block);
    }

    Value* emit_inst(Inst* inst) {
      if (_config.record.has_value()) {
        if (dynmatch(LoadInst, load, inst)) {
          if (_config.record->has(load->aliasing())) {
            Value* aligned_ptr = RecordTape::build_tape_advance(_builder, _tape_ptr, _config.record->min_align, load->type());
            return _builder.build_load(aligned_ptr, load->type(), LoadFlags::None, AliasingGroup(0), 0);
          }
        } else if (dynmatch(StoreInst, store, inst)) {
          if (_config.record->has(store->aliasing())) {
            return nullptr;
          }
        } else if (dynmatch(CondLoadInst, load, inst)) {
          if (_config.record->has(load->aliasing())) {
            Value* aligned_ptr = RecordTape::build_tape_advance(_builder, _tape_ptr, _config.record->min_align, load->type());
            return _builder.build_load(aligned_ptr, load->type(), LoadFlags::None, AliasingGroup(0), 0);
          }
        } else if (dynmatch(CondStoreInst, store, inst)) {
          if (_config.record->has(store->aliasing())) {
            return nullptr;
          }
        } else if (dynmatch(CallInst, call, inst);
                   call && call->callee() == Intrinsic::write_closure && _config.record->has(call->aliasing())) {
          return nullptr;
        }
      }
      return Clone::clone(inst, _builder, _blocks, _values);
    }

    Value* is_const(Value* value, bool allow_overapproximation = false) {
      if (dynamic_cast<Const*>(value) || dynamic_cast<Poison*>(value) ||
          dynamic_cast<Intrinsic*>(value) || dynamic_cast<Symbol*>(value)) {
        return _builder.build_const(Type::Bool, 1);
      } else if (value->is_named()) {
        Value* is_const = _is_const.at((NamedValue*) value);
        if (allow_overapproximation && !is_const) {
          return _builder.build_const(Type::Bool, 0);
        }
        assert(is_const);
        return is_const;
      } else {
        assert(false && "Unknown value");
        return nullptr;
      }
    }

    Value* emit_const_prop(Inst* inst) {
      // all the cases that use the instruction args and call emit_arg need to
      // emit an LLVM Freeze instruction to deal with the possibility of the
      // argument being a poison value. the result of this method must not be
      // poison.
      if (dynamic_cast<PromoteInst*>(inst)) {
        return _builder.build_const(Type::Bool, 1);
      } else if (dynamic_cast<AssumeConstInst*>(inst)) {
        return _builder.build_const(Type::Bool, 1);
      } else if (dynmatch(LoadInst, load, inst)) {
        if (load->flags().has(LoadFlags::Pure)) {
          return is_const(load->arg(0));
        } else {
          return _builder.build_const(Type::Bool, 0);
        }
      } else if (dynmatch(SelectInst, select, inst)) {
        Value* cond_const = is_const(select->arg(0));
        Value* true_const = is_const(select->arg(1));
        Value* false_const = is_const(select->arg(2));
        Value* cond = _builder.build_freeze(emit_arg(select->arg(0)));
        return _builder.fold_or(
          _builder.fold_and(
            cond_const,
            _builder.fold_select(cond, true_const, false_const) // Short-circuit
          ),
          _builder.fold_and(
            _builder.fold_and(
              true_const,
              false_const
            ),
            _builder.fold_eq(
              _builder.build_freeze(emit_arg(select->arg(1))),
              _builder.build_freeze(emit_arg(select->arg(2)))
            )
          )
        );
      } else if (dynmatch(AndInst, and_inst, inst)) {
        Value* a_const = is_const(and_inst->arg(0));
        Value* b_const = is_const(and_inst->arg(1));
        Value* a = _builder.build_freeze(emit_arg(and_inst->arg(0)));
        Value* b = _builder.build_freeze(emit_arg(and_inst->arg(1)));

        Value* res = _builder.fold_and(a_const, b_const);
        // Short-circuit
        res = _builder.fold_or(res, _builder.fold_and(a_const,
          _builder.fold_eq(a, _builder.build_const(a->type(), 0))
        ));
        res = _builder.fold_or(res, _builder.fold_and(b_const,
          _builder.fold_eq(b, _builder.build_const(b->type(), 0))
        ));

        return res;
      } else if (dynmatch(OrInst, or_inst, inst)) {
        Value* a_const = is_const(or_inst->arg(0));
        Value* b_const = is_const(or_inst->arg(1));
        Value* a = _builder.build_freeze(emit_arg(or_inst->arg(0)));
        Value* b = _builder.build_freeze(emit_arg(or_inst->arg(1)));

        Value* res = _builder.fold_and(a_const, b_const);
        // Short-circuit
        res = _builder.fold_or(res, _builder.fold_and(a_const,
          _builder.fold_eq(a, _builder.build_const(a->type(), type_mask(a->type())))
        ));
        res = _builder.fold_or(res, _builder.fold_and(b_const,
          _builder.fold_eq(b, _builder.build_const(b->type(), type_mask(b->type())))
        ));

        return res;
      } else {
        if (inst->has_side_effect() ||
            inst->is_terminator() ||
            dynamic_cast<AllocaInst*>(inst) ||
            dynamic_cast<CondLoadInst*>(inst) ||
            dynamic_cast<CommentInst*>(inst) ||
            dynamic_cast<MetadataInst*>(inst)) {
          return _builder.build_const(Type::Bool, 0);
        }

        Value* all_const = _builder.build_const(Type::Bool, 1);
        for (Value* arg : inst->args()) {
          all_const = _builder.fold_and(all_const, is_const(arg));
        }
        return all_const;
      }
    }

    Value* is_used(Inst* inst, bool allow_overapproximation = false) {
      Value* is_used = _is_used.at(inst);
      if (allow_overapproximation && !is_used) {
        return _builder.build_const(Type::Bool, 1);
      }
      assert(is_used);
      return is_used;
    }

    Value* emit_used(Inst* inst) {
      if (inst->has_side_effect() || inst->is_terminator()) {
        return _builder.build_const(Type::Bool, 1);
      } else {
        Value* used = _builder.build_const(Type::Bool, 0);
        for (Uses::Use use : _uses.at(inst)) {
          Value* use_used = is_used(use.inst, true);
          
          if (is_int_or_bool(use.inst->type()) &&
              // Promote is always constant, but needs this instruction to perform the check
              !dynamic_cast<PromoteInst*>(use.inst)) {
            use_used = _builder.fold_and(
              use_used,
              _builder.fold_not(is_const(use.inst, true))
            );
          }

          if (dynmatch(SelectInst, select, use.inst)) {
            if (use.index > 0) {
              Value* branch_used = _builder.build_freeze(emit_arg(select->arg(0)));
              if (branch_used) {
                if (use.index == 2) {
                  branch_used = _builder.fold_not(branch_used);
                }
                use_used = _builder.fold_and(
                  use_used,
                  _builder.fold_select(
                    is_const(select->arg(0), true),
                    branch_used,
                    _builder.build_const(Type::Bool, 1)
                  )
                );
              }
            }
          }

          used = _builder.fold_or(used, use_used);
        }
        return used;
      }
    }

    Value* emit_built_arg(Value* value) {
      if (dynmatch(Const, constant, value)) {
        return _builder.build_const(
          Type::Ptr, (uint64_t)(void*) constant
        );
      } else if (dynmatch(Poison, poison, value)) {
        return _builder.build_const(Type::Ptr, (uint64_t)(void*) poison);
      } else if (dynmatch(Intrinsic, intrinsic, value)) {
        return _builder.build_const(Type::Ptr, (uint64_t)(void*) intrinsic);
      } else if (dynmatch(Symbol, symbol, value)) {
        return _builder.build_const(
          Type::Ptr, (uint64_t)(void*) symbol
        );
      } else if (value->is_named()) {
        Value* built = _built.at((NamedValue*) value);
        assert(built);
        return built;
      } else {
        assert(false && "Unknown value");
        return nullptr;
      }
    }

    void emit_update_load_const(LoadInst* load, Value* built) {
      Value* is_const_load = _builder.build_call(
        _syms.is_const_inst, Type::Bool, {built}
      );
      if (load->flags().has(LoadFlags::Pure)) {
        is_const_load = _builder.fold_or(is_const_load, is_const(load->arg(0)));
      }
      _is_const[load] = is_const_load;
    }

    Value* emit_build_const_fast(Value* value) {
      if (value->type() == Type::Bool) {
        return _builder.fold_select(
          _builder.build_freeze(value),
          _builder.build_const(Type::Ptr, (uint64_t)(void*) _true_const),
          _builder.build_const(Type::Ptr, (uint64_t)(void*) _false_const)
        );
      }
      Value* bits = nullptr;
      if (value->type() == Type::Ptr) {
        bits = _builder.build_ptr_to_int(value, Type::Int64);
      } else if (value->type() == Type::Float32) {
        bits = _builder.build_resize_u(_builder.build_bit_cast(value, Type::Int32), Type::Int64);
      } else if (value->type() == Type::Float64) {
        bits = _builder.build_bit_cast(value, Type::Int64);
      } else {
        bits = _builder.build_resize_u(value, Type::Int64);
      }
      return _builder.build_call(
        _syms.build_const_fast, Type::Ptr,
        {
          _jitir_builder,
          _builder.build_const(Type::Int32, (uint64_t)value->type()),
          bits
        }
      );
    }

    Value* emit_build_guard_begin(Value* value, Value*& needs_closure) {
      Value* expected = emit_arg(value);
      Value* expected_const = emit_build_const_fast(expected);

      Value* success_built = _builder.build_call(_syms.build_eq, Type::Ptr, {
        _jitir_builder,
        emit_built_arg(value),
        expected_const
      });

      needs_closure = _builder.build_call(_syms.build_guard_begin, Type::Bool, {_jitir_builder, success_built});

      return expected_const;
    }

    void emit_closure(ReentryClosures::Closure& closure) {
      Value* closure_arg = _builder.build_call(_syms.entry_arg, Type::Ptr, {
        _jitir_builder,
        _builder.build_const(Type::Int64, _section->entry()->args().size())
      });

      Value* arg_count = _builder.build_const(Type::Int64, 2 + closure.captures.size());
      Value* write = _builder.build_call(_syms.build_call, Type::Ptr, {
        _jitir_builder,
        emit_built_arg(Intrinsic::write_closure),
        arg_count,
        _builder.build_const(Type::Int32, (uint64_t) Type::Void),
        _builder.build_const(Type::Int32, (uint64_t) CallConv::Default),
        _builder.build_const(Type::Int32, (uint64_t) CallFlags::None),
        _builder.build_const(Type::Int32, 0)
      });
      Value* args = _builder.build_call(_syms.arg_data, Type::Ptr, {write, arg_count});
      _builder.build_store(args, closure_arg, AliasingGroup(0), sizeof(Value*));
      Value* id = _builder.build_call(_syms.build_const_fast, Type::Ptr, {
        _jitir_builder,
        _builder.build_const(Type::Int32, (uint64_t) Type::Int32),
        _builder.build_const(Type::Int64, closure.id)
      });
      _builder.build_store(args, id, AliasingGroup(0), 2 * sizeof(Value*));

      size_t index = 3;
      for (const ReentryClosures::Capture& capture : closure.captures) {
        _builder.build_store(args, emit_built_arg(capture.value), AliasingGroup(0), index * sizeof(Value*));
        index++;
      }

      if (_reentry_closures) {
        Value* reentry_fn_const = _builder.build_call(_syms.build_const_fast, Type::Ptr, {
          _jitir_builder,
          _builder.build_const(Type::Int32, (uint64_t) Type::Ptr),
          _builder.build_ptr_to_int(_reentry_fn, Type::Int64)
        });
        Value* call = _builder.build_call(_syms.build_call, Type::Ptr, {
          _jitir_builder,
          reentry_fn_const,
          _builder.build_const(Type::Int64, 1),
          _builder.build_const(Type::Int32, (uint64_t) Type::Void),
          _builder.build_const(Type::Int32, (uint64_t) CallConv::PreserveNone),
          _builder.build_const(Type::Int32, (uint64_t) CallFlags()),
          _builder.build_const(Type::Int32, 0)
        });
        _builder.build_call(_syms.set_arg, Type::Void, {
          call,
          _builder.build_const(Type::Int64, 1),
          closure_arg
        });
      }
    }

    void emit_guard_end(Value* needs_closure, Inst* inst) {
      Block* closure_block = _builder.build_block_after(_builder.block());
      Block* continuation = _builder.build_block_after(closure_block);
      _builder.build_branch(needs_closure, closure_block, continuation);
      _builder.move_to_end(closure_block);
      if (_reentry_closures) {
        emit_closure(_reentry_closures->reusing_at(inst));
      }
      _builder.build_call(_syms.build_guard_end, Type::Void, {_jitir_builder});
      _builder.build_jump(continuation);
      _builder.move_to_end(continuation);
    }

    Value* emit_build_dynamic_inst(Inst* inst, const std::vector<Value*>& args) {
      if (dynmatch(AllocaInst, alloca, inst)) {
        return _builder.build_call(_syms.build_shared_alloca, Type::Ptr, {
          _jitir_builder,
          _builder.build_const(Type::Ptr, (uint64_t)(void*)alloca),
          _builder.build_const(Type::Int64, alloca->size()),
          _builder.build_const(Type::Int32, alloca->align())
        });
      } else if (dynmatch(SelectInst, select, inst)) {
        return emit_branch(
          is_const(select->cond()),
          Type::Ptr,
          [&]() -> Value* {
            Value* cond = _builder.build_freeze(emit_arg(select->cond()));
            return _builder.fold_select(cond, args[1], args[2]);
          },
          [&]() -> Value* {
            return build_build_inst(_builder, inst, _jitir_builder, args, _blocks, _syms);
          }
        );
      }
      return build_build_inst(_builder, inst, _jitir_builder, args, _blocks, _syms);
    }

    Value* emit_build_inst(Inst* inst) {
      if (_config.comments &&
          !dynamic_cast<CommentInst*>(inst)) {
        std::ostringstream comment_stream;
        inst->write_arg(comment_stream);
        comment_stream << " = ";
        inst->write(comment_stream);
        _builder.build_call(_syms.build_comment, Type::Ptr, {
          _jitir_builder,
          _genext_section->context().build_symbol(Type::Ptr, comment_stream.str())
        });
      }

      Value* built = emit_branch(
        is_used(inst),
        Type::Ptr,
        [&]() -> Value* {
          if (dynmatch(PromoteInst, promote, inst)) {
            if (!_binding_time_groups.is_static(promote->arg(0))) {
              return emit_branch(
                is_const(promote->arg(0)),
                Type::Ptr,
                [&]() -> Value* {
                  return emit_built_arg(promote->arg(0));
                },
                [&]() -> Value* {
                  Value* needs_closure;
                  Value* built_const = emit_build_guard_begin(promote->arg(0), needs_closure);
                  emit_guard_end(needs_closure, promote);
                  return built_const;
                }
              );
            } else {
              return emit_built_arg(promote->arg(0));
            }
          } else if (dynmatch(AssumeConstInst, assume_const, inst)) {
            if (is_int_or_bool(assume_const->type())) {
              return emit_build_const_fast(emit_arg(inst));
            } else {
              return emit_built_arg(assume_const->arg(0));
            }
          }

          std::vector<Value*> args;
          for (Value* arg : inst->args()) {
            args.push_back(emit_built_arg(arg));
          }

          if (is_int_or_bool(inst->type())) {
            auto trace_const = [&]() -> Value* {
              if (_trace_capabilities.can_trace_const(inst)) {
                return emit_build_const_fast(emit_arg(inst));
              }

              return _builder.build_const(Type::Ptr, 0);
            };
            if (_trace_capabilities.can_trace_const(inst) && !_trace_capabilities.can_trace_inst(inst)) {
              // This only happens for always const values, so we do not need to check is_const(inst)
              return trace_const();
            } else {
              return emit_branch(
                is_const(inst),
                Type::Ptr,
                trace_const,
                [&]() -> Value* {
                  if (_trace_capabilities.can_trace_inst(inst)) {
                    return emit_build_dynamic_inst(inst, args);
                  }
                  return _builder.build_const(Type::Ptr, 0);
                }
              );
            }
          } else {
            if (_trace_capabilities.any(inst)) {
              return emit_build_dynamic_inst(inst, args);
            }
          }

          return _builder.build_const(Type::Ptr, 0);
        },
        [&]() -> Value* {
          return _builder.build_const(Type::Ptr, 0);
        }
      );

      if (dynmatch(LoadInst, load, inst)) {
        emit_update_load_const(load, built);
      }

      return built;
    }

    void emit_generating_extension(Block* block) {
      ActionQueue queue;

      std::unordered_map<Value*, ActionGroup*> emit_groups;
      std::unordered_map<Value*, ActionGroup*> const_groups;
      std::unordered_map<Value*, ActionGroup*> used_groups;
      ActionGroup* last_emit_group = nullptr;
      ActionGroup* last_build_group = nullptr;

      constexpr const size_t PRIO_MAX = 100;
      constexpr const size_t PRIO_OVERAPPROX_USED = 50;

      for (Inst* inst : *block) {
        if (inst->is_terminator()) {
          continue;
        }

        std::ostringstream name_stream;
        inst->write(name_stream);
        std::string name = name_stream.str();

        ActionGroup* emit_group = queue.add(name);
        ActionGroup* const_group = queue.add(name);
        ActionGroup* used_group = queue.add(name);
        ActionGroup* build_group = queue.add(name);

        std::vector<ActionGroup*> emit_deps;
        for (Value* arg : inst->args()) {
          if (emit_groups.find(arg) != emit_groups.end()) {
            emit_deps.push_back(emit_groups.at(arg));
          }
        }
        bool ordered_emit = inst->has_side_effect() || inst->could_trap() ||
                            dynamic_cast<LoadInst*>(inst) || dynamic_cast<CondLoadInst*>(inst) ||
                            is_lifetime_marker(inst);
        if (ordered_emit) {
          emit_deps.push_back(last_emit_group);
        }

        emit_group->add("emit", PRIO_MAX, emit_deps, {}, [inst, this](){
          _values[inst] = emit_inst(inst);  
        });

        std::vector<ActionGroup*> const_deps;
        if (!dynamic_cast<PromoteInst*>(inst) &&
            !dynamic_cast<AssumeConstInst*>(inst)) {
          const_deps.push_back(emit_group);
          for (Value* arg : inst->args()) {
            if (const_groups.find(arg) != const_groups.end()) {
              const_deps.push_back(const_groups.at(arg));
            }
          }
        }

        const_group->add("const", PRIO_MAX, const_deps, {}, [inst, this](){
          _is_const[inst] = emit_const_prop(inst);
        });

        std::vector<ActionGroup*> build_deps = {const_group, used_group, last_build_group};
        if (dynamic_cast<PromoteInst*>(inst)) {
          build_deps.push_back(emit_group);
          if (const_groups.find(inst->arg(0)) != const_groups.end()) {
            build_deps.push_back(const_groups.at(inst->arg(0)));
          }
        }
        build_group->add("build", PRIO_MAX, build_deps, {}, [inst, this](){
          _built[inst] = emit_build_inst(inst);
        });

        emit_groups[inst] = emit_group;
        
        if (ordered_emit) {
          last_emit_group = emit_group;
        }

        if (dynmatch(LoadInst, load, inst)) {
          const_groups[inst] = build_group;
        } else {
          const_groups[inst] = const_group;
        }

        used_groups[inst] = used_group;

        last_build_group = build_group;
      }

      std::unordered_map<Inst*, bool> always_used;
      for (Inst* inst : block->rev_range()) {
        if (inst->is_terminator()) {
          continue;
        }

        always_used[inst] = false;
        if (inst->has_side_effect() ||
            dynamic_cast<PromoteInst*>(inst) ||
            dynamic_cast<CommentInst*>(inst) ||
            dynamic_cast<MetadataInst*>(inst) ||
            (_reentry_closures && _reentry_closures->is_captured(inst))) {
          always_used[inst] = true;
        } else {
          for (Uses::Use use : _uses.at(inst)) {
            if (always_used.find(use.inst) == always_used.end()) {
              always_used[inst] = true; // Used outside of current block or in terminator
            }
          }
        }
      }
            
      for (Inst* inst : *block) {
        if (inst->is_terminator()) {
          continue;
        }

        ActionGroup* used_group = used_groups[inst];

        if (always_used.at(inst)) {
          used_group->add("always used", PRIO_MAX, {}, {}, [inst, this](){
            _is_used[inst] = _builder.build_const(Type::Bool, 1);
          });
        } else {
          std::vector<ActionGroup*> used_deps;

          for (Uses::Use use : _uses.at(inst)) {
            if (used_groups.find(use.inst) != used_groups.end()) {
              used_deps.push_back(used_groups.at(use.inst));
            }

            if (const_groups.find(use.inst) != const_groups.end()) {
              used_deps.push_back(const_groups.at(use.inst));
            }

            if (dynmatch(SelectInst, select, use.inst)) {
              if (use.index > 0 && emit_groups.find(select->cond()) != emit_groups.end()) {
                used_deps.push_back(emit_groups.at(select->cond()));
                used_deps.push_back(const_groups.at(select->cond()));
              }
            }
          }

          size_t prio = PRIO_MAX;
          if (dynmatch(LoadInst, load, inst)) {
            prio++;
          }
          used_group->add("used", prio, {}, used_deps, [inst, this](){
            _is_used[inst] = emit_used(inst);
          });
        }
      }

      _builder.move_to_end(_blocks.at(block));
      queue.run();

      Inst* inst = block->terminator();
      assert(inst);
      if (dynmatch(BranchInst, branch, inst)) {
        if (!_binding_time_groups.is_static(branch->cond())) {
          Value* needs_closure;
          emit_build_guard_begin(branch->arg(0), needs_closure);
          emit_guard_end(needs_closure, branch);
        }
      } else if (dynmatch(JumpInst, jump, inst)) {
        std::vector<Value*> args;
        for (Value* arg : jump->args()) {
          args.push_back(emit_arg(arg));
          args.push_back(is_const(arg));
          args.push_back(emit_built_arg(arg));
        }
        _builder.build_jump(_blocks.at(jump->block()), args);
        return;
      }
      _values[inst] = emit_inst(inst);
    }
  public:
    CreateGenExt(Section* section,
                 Section* genext_section,
                 const Config& config = Config(),
                 ReentryClosures* reentry_closures = nullptr):
        Pass(section),
        _section(section),
        _genext_section(genext_section),
        _reentry_closures(reentry_closures),
        _config(config),
        _builder(genext_section),
        _uses(section),
        _binding_time_groups(section),
        _trace_capabilities(section, _binding_time_groups, reentry_closures) {

      section->autoname();
      _blocks.init(section);
      _is_const.init(section);
      _is_used.init(section);
      _built.init(section);
      _values.init(section);

      _syms = GenExtSymbols(_genext_section->context());
      _false_const = _section->context().build_const(Type::Bool, 0);
      _true_const = _section->context().build_const(Type::Bool, 1);

      std::vector<Type> entry_arg_types;
      for (Arg* arg : section->entry()->args()) {
        entry_arg_types.push_back(arg->type());
      }
      entry_arg_types.push_back(Type::Ptr);
      if (_config.record.has_value()) {
        entry_arg_types.push_back(Type::Ptr);
      }
      if (_reentry_closures) {
        entry_arg_types.push_back(Type::Ptr);
      }
      _builder.move_to_end(_builder.build_block(entry_arg_types));

      size_t next_arg_index = _section->entry()->args().size();
      _jitir_builder = _genext_section->entry()->arg(next_arg_index++);
      if (_config.record.has_value()) {
        _tape_ptr = _genext_section->entry()->arg(next_arg_index++);
      }
      if (_reentry_closures) {
        _reentry_fn = _genext_section->entry()->arg(next_arg_index++);
      }

      for (Block* block : *section) {
        std::vector<Type> arg_types;
        for (Arg* arg : block->args()) {
          arg_types.push_back(arg->type()); // values
          arg_types.push_back(Type::Bool); // is_const
          arg_types.push_back(Type::Ptr); // built
        }

        Block* genext_block = _builder.build_block(arg_types);
        _blocks[block] = genext_block;

        size_t index = 0;
        for (Arg* arg : block->args()) {
          _values[arg] = genext_block->arg(index++);
          _is_const[arg] = genext_block->arg(index++);
          _built[arg] = genext_block->arg(index++);
        }
      }

      std::vector<Value*> entry_jump_args;
      for (Arg* arg : section->entry()->args()) {
        entry_jump_args.push_back(_genext_section->entry()->arg(arg->index()));
        entry_jump_args.push_back(_builder.build_const(Type::Bool, 0)); // is_const
        entry_jump_args.push_back(_builder.build_call(
          _syms.entry_arg, Type::Ptr,
          {
            _jitir_builder,
            _builder.build_const(Type::Int64, arg->index())
          }
        ));
      }
      _builder.build_jump(_blocks.at(section->entry()), entry_jump_args);

      for (Block* block : *section) {
        emit_generating_extension(block);
      }
    }
  };
}
