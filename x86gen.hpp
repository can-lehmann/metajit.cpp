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

#include <variant>
#include <fstream>

#include <stdlib.h>

#include "jitir.hpp"
#include "codeheap.hpp"

namespace metajit {
  class RegClass {
    uint32_t _mask;
  public:
    constexpr explicit RegClass(uint32_t mask = 0): _mask(mask) {}

    static constexpr RegClass X86_INT() { return RegClass(0xffff); }
    static constexpr RegClass X86_FLOAT() { return RegClass(0xffff0000); }

    constexpr uint32_t mask() const { return _mask; }

    constexpr bool operator==(RegClass other) const { return _mask == other._mask; }
  };

  class Reg {
  public:
    enum class Kind {
      Invalid, Virtual, Physical
    };
  private:
    Kind _kind = Kind::Invalid;
    size_t _id = 0;
  public:
    constexpr Reg() {}
    constexpr Reg(Kind kind, size_t id): _kind(kind), _id(id) {}

    static constexpr Reg phys(size_t id) {
      return Reg(Kind::Physical, id);
    }

    static constexpr Reg X86_RAX() { return phys(0); }
    static constexpr Reg X86_RCX() { return phys(1); }
    static constexpr Reg X86_RDX() { return phys(2); }
    static constexpr Reg X86_RBX() { return phys(3); }
    static constexpr Reg X86_RSP() { return phys(4); }
    static constexpr Reg X86_RBP() { return phys(5); }
    static constexpr Reg X86_RSI() { return phys(6); }
    static constexpr Reg X86_RDI() { return phys(7); }
    static constexpr Reg X86_R8() { return phys(8); }
    static constexpr Reg X86_R9() { return phys(9); }
    static constexpr Reg X86_R10() { return phys(10); }
    static constexpr Reg X86_R11() { return phys(11); }
    static constexpr Reg X86_R12() { return phys(12); }
    static constexpr Reg X86_R13() { return phys(13); }
    static constexpr Reg X86_R14() { return phys(14); }
    static constexpr Reg X86_R15() { return phys(15); }
    static constexpr Reg X86_XMM(size_t index) { return phys(16 + index); }

    static constexpr Reg virt(size_t id) {
      return Reg(Kind::Virtual, id);
    }

    Kind kind() const { return _kind; }
    size_t id() const { return _id; }

    bool is_invalid() const { return _kind == Kind::Invalid; }
    bool is_virtual() const { return _kind == Kind::Virtual; }
    bool is_physical() const { return _kind == Kind::Physical; }

    bool operator==(const Reg& other) const {
      if (_kind == other._kind) {
        switch (_kind) {
          case Kind::Invalid: return true;
          case Kind::Virtual:
          case Kind::Physical:
            return _id == other._id;
        }
      }
      return false;
    }

    bool operator!=(const Reg& other) const {
      return !(*this == other);
    }

    bool operator<(const Reg& other) const {
      if (_kind != other._kind) {
        return _kind < other._kind;
      }
      return _id < other._id;
    }

    void write(std::ostream& stream) const {
      switch (_kind) {
        case Kind::Invalid:
          stream << "<INVALID>";
        break;
        case Kind::Virtual:
          stream << "v" << _id;
        break;
        case Kind::Physical:
          stream << "p" << _id;
        break;
      }
    }
  };

}

std::ostream& operator<<(std::ostream& stream, const metajit::Reg& reg) {
  reg.write(stream);
  return stream;
}

namespace metajit {
  class X86Block;

  class X86Inst: public lwir::LinkedListItem<X86Inst> {
  public:
    enum class Kind {
      #define x86_inst(name, ...) name,
      #include "x86insts.inc.hpp"
    };

    struct Mem {
      Reg base;
      size_t scale = 0;
      Reg index;
      int32_t disp = 0;

      Mem() {}
      Mem(Reg _base): base(_base) {}
      Mem(Reg _base, int32_t _disp): base(_base), disp(_disp) {}
      Mem(Reg _base, size_t _scale, Reg _index, int32_t _disp):
        base(_base), scale(_scale), index(_index), disp(_disp) {}

      void write(std::ostream& stream) const {
        stream << "[" << base;
        if (scale != 0) {
          stream << " + " << index << " * " << scale;
        }
        if (disp != 0) {
          stream << " + " << disp;
        }
        stream << "]";
      }

      bool is_invalid() const {
        return base.is_invalid();
      }
    };

    using RM = std::variant<std::monostate, Reg, Mem>;
    using Imm = std::variant<std::monostate, uint64_t, X86Block*, Reg>;
  private:
    Kind _kind;
    Reg _reg;
    RM _rm;
    Imm _imm;
    void* _data = nullptr;
    size_t _name = 0;
  public:
    X86Inst(Kind kind): _kind(kind) {}
    
    Kind kind() const { return _kind; }
    Reg reg() const { return _reg; }
    Reg vvvv() const {
      if (std::holds_alternative<Reg>(_imm)) {
        return std::get<Reg>(_imm);
      }
      return Reg();
    }
    RM rm() const { return _rm; }
    Imm imm() const { return _imm; }
    void* data() const { return _data; }

    X86Inst& set_kind(Kind kind) { _kind = kind; return *this; }
    X86Inst& set_vvvv(Reg reg) { _imm = reg; return *this; }
    X86Inst& set_reg(Reg reg) { _reg = reg; return *this; }
    X86Inst& set_rm(const RM& rm) { _rm = rm; return *this; }
    X86Inst& set_imm(const Imm& imm) { _imm = imm; return *this; }
    X86Inst& set_data(void* data) { _data = data; return *this; }

    size_t name() const { return _name; }
    void set_name(size_t name) { _name = name; }

    template <class Fn>
    void visit_regs(const Fn& fn) {
      if (!_reg.is_invalid()) {
        fn(_reg);
      }

      if (std::holds_alternative<Reg>(_imm)) {
        fn(std::get<Reg>(_imm));
      }

      if (std::holds_alternative<Reg>(_rm)) {
        fn(std::get<Reg>(_rm));
      } else if (std::holds_alternative<Mem>(_rm)) {
        Mem& mem = std::get<Mem>(_rm);
        fn(mem.base);
        if (!mem.index.is_invalid()) {
          fn(mem.index);
        }
      }
    }

    template <class UseFn, class DefFn>
    void visit_use_then_def(const UseFn& use_fn, const DefFn& def_fn) const {
      RM reg = std::monostate();
      if (!_reg.is_invalid()) {
        reg = _reg;
      }
      RM rm = _rm;
      RM vvvv = this->vvvv();

      auto use = [&](RM rm) {
        if (std::holds_alternative<Reg>(rm)) {
          use_fn(std::get<Reg>(rm));
        } else if (std::holds_alternative<Mem>(rm)) {
          Mem mem = std::get<Mem>(rm);
          use_fn(mem.base);
          if (!mem.index.is_invalid()) {
            use_fn(mem.index);
          }
        }
      };

      auto def = [&](RM rm) {
        if (std::holds_alternative<Reg>(rm)) {
          def_fn(std::get<Reg>(rm));
        } else {
          use(rm);
        }
      };

      switch (_kind) {
        #define x86_inst(name, lowercase, usedef, ...) \
          case Kind::name: usedef; break;
        #include "x86insts.inc.hpp"
      }
    }

    template <class UseFn>
    void visit_uses(const UseFn& use_fn) const {
      visit_use_then_def(use_fn, [](Reg) {});
    }

    template <class DefFn>
    void visit_defs(const DefFn& def_fn) const {
      visit_use_then_def([](Reg) {}, def_fn);
    }

    void write(std::ostream& stream) const;
  };

  class X86Block {
  private:
    lwir::LinkedList<X86Inst> _insts;
    X86Block* _loop = nullptr;
    Reg* _regalloc = nullptr;
    size_t _name = 0;
  public:
    X86Block() {}

    size_t name() const { return _name; }
    void set_name(size_t name) { _name = name; }

    Reg* regalloc() const { return _regalloc; }
    void set_regalloc(Reg* regalloc) { _regalloc = regalloc; }

    lwir::LinkedList<X86Inst>& insts() { return _insts; }

    auto begin() { return _insts.begin(); }
    auto end() { return _insts.end(); }

    X86Inst* first() { return _insts.first(); }
    X86Inst* last() { return _insts.last(); }

    auto rev_range() { return _insts.rev_range(); }

    X86Block* loop() const { return _loop; }
    void set_loop(X86Block* loop) { _loop = loop; }

    void add_incoming(X86Block* from) {
      if (from->name() >= _name) {
        if (!_loop || from->name() > _loop->name()) {
          _loop = from;
        }
      }
    }

    void insert_before(X86Inst* before, X86Inst* inst) {
      _insts.insert_before(before, inst);
    }

    void write(std::ostream& stream) {
      stream << "b" << _name;
      if (_loop) {
        stream << " loop until b" << _loop->name();
      }
      stream << ":\n";
      for (X86Inst* inst : _insts) {
        stream << "  ";
        inst->write(stream);
        stream << '\n';        
      }
    }
  };

  void X86Inst::write(std::ostream& stream) const {
    if (_kind == Kind::Comment) {
      stream << "; " << (const char*) _data;
      return;
    }

    switch (_kind) {
      #define x86_inst(name, lowercase, ...) \
        case Kind::name: stream << #lowercase; break;
      #include "x86insts.inc.hpp"
    }

    if (!_reg.is_invalid()) {
      stream << " reg=" << _reg;
    }

    if (std::holds_alternative<Reg>(_rm)) {
      stream << " rm=" << std::get<Reg>(_rm);
    } else if (std::holds_alternative<Mem>(_rm)) {
      Mem mem = std::get<Mem>(_rm);
      stream << " rm=";
      mem.write(stream);
    }

    if (std::holds_alternative<uint64_t>(_imm)) {
      stream << " imm=" << std::get<uint64_t>(_imm);
    } else if (std::holds_alternative<X86Block*>(_imm)) {
      stream << " imm=b" << std::get<X86Block*>(_imm)->name();
    } else if (std::holds_alternative<Reg>(_imm)) {
      stream << " vvvv=" << std::get<Reg>(_imm);
    }
  }

  struct X86CallData {
    CallConv call_conv;
    lwir::Span<Reg> args;
    Reg ret;
  };

  struct X86ReentryPointData {
    size_t index = 0;
    lwir::Span<Reg> args;
  };

  class X86InstBuilder {
  private:
    Allocator& _allocator;
    X86Block* _block = nullptr;
    X86Inst* _insert_pos = nullptr;

    X86Inst& build(X86Inst::Kind kind) {
      X86Inst* inst = (X86Inst*) _allocator.alloc(sizeof(X86Inst), alignof(X86Inst));
      new (inst) X86Inst(kind);
      _block->insert_before(_insert_pos, inst);
      return *inst;
    }
  public:
    X86InstBuilder(Allocator& allocator, X86Block* block):
      _allocator(allocator),
      _block(block),
      _insert_pos(nullptr) {}
    
    X86Block* block() const { return _block; }
    void set_block(X86Block* block) { _block = block; }

    void move_before(X86Block* block, X86Inst* inst) {
      _block = block;
      _insert_pos = inst;
    }

    void move_to_begin(X86Block* block) {
      _block = block;
      _insert_pos = block->first();
    }

    X86Block* build_block() {
      X86Block* block = (X86Block*) _allocator.alloc(sizeof(X86Block), alignof(X86Block));
      new (block) X86Block();
      return block;
    }

    #define ternop_x86_inst(kind, name, ...) \
      X86Inst* name(Reg dst, Reg src, X86Inst::RM rm) { \
        return &build(X86Inst::Kind::kind).set_reg(dst).set_vvvv(src).set_rm(rm); \
      }

    #define binop_x86_inst(kind, name, ...) \
      X86Inst* name(Reg dst, X86Inst::RM src) { \
        return &build(X86Inst::Kind::kind).set_reg(dst).set_rm(src); \
      }
    
    #define cond_store_x86_inst(kind, name, ...) \
      X86Inst* name(X86Inst::RM dst, Reg src, Reg enable) { \
        return &build(X86Inst::Kind::kind).set_rm(dst).set_reg(src).set_vvvv(enable); \
      }

    #define rev_binop_x86_inst(kind, name, ...) \
      X86Inst* name(X86Inst::RM dst, Reg src) { \
        return &build(X86Inst::Kind::kind).set_rm(dst).set_reg(src); \
      }
    
    #define imm_binop_x86_inst(kind, name, ...) \
      X86Inst* name(X86Inst::RM dst, X86Inst::Imm imm) { \
        return &build(X86Inst::Kind::kind).set_rm(dst).set_imm(imm); \
      }

    #define jmp_x86_inst(kind, name, ...) \
      X86Inst* name(X86Block* imm) { \
        return &build(X86Inst::Kind::kind).set_imm(imm); \
      }

    #define unop_x86_inst(kind, name, ...) \
      X86Inst* name(X86Inst::RM rm) { \
        return &build(X86Inst::Kind::kind).set_rm(rm); \
      }
    
    #define op0_x86_inst(kind, name, ...) \
      X86Inst* name() { \
        return &build(X86Inst::Kind::kind); \
      }

    #include "x86insts.inc.hpp"

    X86Inst* mov64_imm64(Reg dst, X86Inst::Imm imm) {
      return &build(X86Inst::Kind::Mov64Imm64).set_rm(dst).set_imm(imm);
    }
    
    X86Inst* lea32(Reg dst, X86Inst::Mem src) {
      return &build(X86Inst::Kind::Lea32).set_reg(dst).set_rm(src);
    }

    X86Inst* lea64(Reg dst, X86Inst::Mem src) {
      return &build(X86Inst::Kind::Lea64).set_reg(dst).set_rm(src);
    }

    X86Inst* imul64_imm(Reg dst, X86Inst::RM src, X86Inst::Imm imm) {
      return &build(X86Inst::Kind::IMul64Imm).set_reg(dst).set_rm(src).set_imm(imm);
    }

    X86Inst* comment(const std::string& text) {
      char* data = (char*) _allocator.alloc(text.size() + 1, alignof(char));
      std::copy(text.c_str(), text.c_str() + text.size(), data);
      data[text.size()] = '\0';
      return &build(X86Inst::Kind::Comment).set_data(data);
    }

    X86Inst* reentry_point_marker(X86ReentryPointData* data) {
      return &build(X86Inst::Kind::ReentryPoint).set_data(data);
    }

    lwir::Span<Reg> alloc_regs(size_t count) {
      return lwir::Span<Reg>((Reg*) _allocator.alloc(sizeof(Reg) * count, alignof(Reg)), count);
    }

    X86Inst* call(Reg callee, Reg ret, CallConv call_conv, lwir::Span<Reg> args) {
      X86CallData* data = new (_allocator.alloc<X86CallData>()) X86CallData();
      data->call_conv = call_conv;
      data->args = args;
      data->ret = ret;
      return &build(X86Inst::Kind::Call).set_rm(callee).set_data(data);
    }
  };

  class CallConvInfo {
  private:
    lwir::Span<const Reg> _arg_regs;
    lwir::Span<const Reg> _preserved_regs;
    Reg _ret_reg;
    Reg _fp_ret_reg;

    static constexpr Reg preserve_none_arg_regs[] = {
      Reg::X86_R12(), Reg::X86_R13(), Reg::X86_R14(), Reg::X86_R15(),
      Reg::X86_RDI(), Reg::X86_RSI(), Reg::X86_RDX(), Reg::X86_RCX(),
      Reg::X86_R8(), Reg::X86_R9(), Reg::X86_R11(), Reg::X86_RAX()
    };

    static constexpr Reg preserve_none_preserved_regs[] = {};

    static constexpr Reg default_arg_regs[] = {
      Reg::X86_RDI(), Reg::X86_RSI(), Reg::X86_RDX(), Reg::X86_RCX(),
      Reg::X86_R8(), Reg::X86_R9()
    };

    static constexpr Reg default_preserved_regs[] = {
      Reg::X86_RBX(), Reg::X86_RBP(), Reg::X86_R12(), Reg::X86_R13(),
      Reg::X86_R14(), Reg::X86_R15()
    };

    static constexpr Reg fp_arg_regs[] = {
      Reg::X86_XMM(0), Reg::X86_XMM(1), Reg::X86_XMM(2), Reg::X86_XMM(3),
      Reg::X86_XMM(4), Reg::X86_XMM(5), Reg::X86_XMM(6), Reg::X86_XMM(7)
    };
  public:
    CallConvInfo(CallConv call_conv) {
      switch (call_conv) {
        case CallConv::PreserveNone:
          _arg_regs = lwir::Span<const Reg>(preserve_none_arg_regs, sizeof(preserve_none_arg_regs) / sizeof(preserve_none_arg_regs[0]));
          _preserved_regs = lwir::Span<const Reg>(preserve_none_preserved_regs, sizeof(preserve_none_preserved_regs) / sizeof(preserve_none_preserved_regs[0]));
          _ret_reg = Reg::X86_RAX();
          _fp_ret_reg = Reg::X86_XMM(0);
        break;
        case CallConv::Default:
          _arg_regs = lwir::Span<const Reg>(default_arg_regs, sizeof(default_arg_regs) / sizeof(default_arg_regs[0]));
          _preserved_regs = lwir::Span<const Reg>(default_preserved_regs, sizeof(default_preserved_regs) / sizeof(default_preserved_regs[0]));
          _ret_reg = Reg::X86_RAX();
          _fp_ret_reg = Reg::X86_XMM(0);
        break;
        default:
          assert(false && "Unsupported calling convention");
      }
    }

    size_t int_arg_count() const { return _arg_regs.size(); }
    size_t float_arg_count() const { return sizeof(fp_arg_regs) / sizeof(fp_arg_regs[0]); }

    Reg int_arg(size_t index) const { return _arg_regs.at(index); }
    Reg float_arg(size_t index) const {
      return lwir::Span<const Reg>(fp_arg_regs, sizeof(fp_arg_regs) / sizeof(fp_arg_regs[0])).at(index);
    }
    const lwir::Span<const Reg>& preserved() const { return _preserved_regs; }
    
    Reg preserved(size_t index) const { return _preserved_regs.at(index); }
    Reg ret(RegClass reg_class = RegClass::X86_INT()) const {
      if (reg_class == RegClass::X86_FLOAT()) {
        return _fp_ret_reg;
      } else {
        return _ret_reg;
      }
    }

    // TODO: Optimize

    bool is_preserved(Reg reg) const {
      for (Reg preserved_reg : _preserved_regs) {
        if (reg == preserved_reg) {
          return true;
        }
      }
      return false;
    }
  };

  class SymbolMap {
  private:
    std::unordered_map<std::string, uint64_t> _values;
  public:
    void add(const std::string& name, uint64_t addr) {
      _values[name] = addr;
    }

    void add(const std::string& name, void* addr) {
      add(name, (uint64_t)(uintptr_t) addr);
    }

    uint64_t at(const std::string& name) const {
      return _values.at(name);
    }
  };

  class X86CodeGen: public Pass<X86CodeGen> {
  public:
    enum class Mode {
      JIT, AOT
    };

    struct Stats {
      Timer total;
      Timer isel;
      Timer regalloc;
      Timer peephole;
    };
  private:
    static void intrinsic_memset(void* ptr, uint8_t value, uint64_t size) {
      if (size != 0) {
        std::memset(ptr, value, size);
      }
    }

    static void intrinsic_memcpy(void* dest, const void* source, uint64_t size) {
      if (size != 0) {
        std::memcpy(dest, source, size);
      }
    }

    static RegClass reg_class(Reg preg) {
      assert(preg.is_physical());
      if (preg.id() < Reg::X86_XMM(0).id()) {
        return RegClass::X86_INT();
      } else {
        return RegClass::X86_FLOAT();
      }
    }

    static RegClass reg_class(Type type) {
      if (is_float(type)) {
        return RegClass::X86_FLOAT();
      } else {
        return RegClass::X86_INT();
      }
    }

    struct Interval {
      size_t min = 0;
      size_t max = 0;

      Interval(): min(~size_t(0)), max(0) {}

      bool empty() const {
        return max < min;
      }

      void incl(size_t value) {
        if (value < min) {
          min = value;
        }
        if (value > max) {
          max = value;
        }
      }

      void write(std::ostream& stream) const {
        if (empty()) {
          stream << "{}";
        } else {
          stream << "[" << min << "; " << max << "]";          
        }
      }
    };

    struct VRegInfo {
      RegClass reg_class = RegClass::X86_INT();
      Reg fixed;
      Interval interval;
      Reg current_reg;
      size_t stack_offset = ~size_t(0);
    };
  public:
    struct ReentryPointRecord {
      ReentryPointInst* inst = nullptr;
      std::vector<size_t> arg_offsets;
      size_t code_offset = 0;
    };
  private:
    std::vector<ReentryPointRecord> _reentry_points;

    Section* _section;
    Allocator& _allocator;
    Mode _mode;
    const SymbolMap& _symbols;

    std::vector<X86Block*> _blocks;
    X86InstBuilder _builder;

    NameMap<void*> _memory_deps;
    NameMap<size_t> _use_counts;

    NameMap<Reg> _vregs;
    lwir::Span<Reg> _input_vregs;
    std::vector<VRegInfo> _vreg_info;

    #ifdef METAJIT_STATS
    Stats _stats;
    #endif
    
    void move_call_arg(Reg dst, Value* value) {
      if (dynamic_cast<Const*>(value)) {
        move(dst, vreg(value));
        return;
      }
      switch (type_size(value->type())) {
        case 1: _builder.movzx8to64(dst, vreg(value)); break;
        case 2: _builder.movzx16to64(dst, vreg(value)); break;
        default: move(dst, vreg(value)); break;
      }
    }

    static size_t stack_arg_count(CallInst* call) {
      if (call->callee() == Intrinsic::write_closure) {
        return 0;
      }
      CallConvInfo info(call->call_conv());
      size_t int_count = 0;
      size_t float_count = 0;
      for (size_t it = 1; it < call->args().size(); it++) {
        if (is_float(call->arg(it)->type())) {
          float_count++;
        } else {
          int_count++;
        }
      }
      return int_count - std::min(int_count, info.int_arg_count()) +
             float_count - std::min(float_count, info.float_arg_count());
    }

    void memory_deps() {
      size_t max_stack_args = 0;
      for (Block* block : *_section) {
        std::unordered_map<AliasingGroup, void*> last_store;
        void* last_clobber = block;
        void* last_write = block;
        for (Inst* inst : *block) {
          if (dynamic_cast<MetadataInst*>(inst)) {
            continue;
          }
          for (Value* arg : inst->args()) {
            if (arg->is_named()) {
              _use_counts[(NamedValue*) arg]++;
            }
          }
          #define find_dep(inst) \
            void* dep = last_clobber; \
            if (inst->aliasing() == 0) { \
              dep = last_write; \
            } else if (auto previous = last_store.find(inst->aliasing()); previous != last_store.end()) { \
              dep = previous->second; \
            } \
            _memory_deps[inst] = dep;

          if (dynmatch(LoadInst, load, inst)) {
            find_dep(load);
          } else if (dynmatch(StoreInst, store, inst)) {
            find_dep(store);
            last_write = store;
            if (store->aliasing() == 0) {
              last_clobber = store;
              last_store.clear();
            } else {
              last_store[store->aliasing()] = store;
            }
          } else if (dynmatch(CondStoreInst, store, inst)) {
            _memory_deps[inst] = (void*) block;
            last_write = store;
            if (store->aliasing() == 0) {
              last_clobber = store;
              last_store.clear();
            } else {
              last_store[store->aliasing()] = store;
            }
          } else if (dynmatch(CallInst, call, inst)) {
            max_stack_args = std::max(max_stack_args, stack_arg_count(call));
            if (!call->has_side_effect()) {
              _memory_deps[inst] = nullptr;
              continue;
            }
            _memory_deps[inst] = (void*) block;
            last_write = call;
            if (call->aliasing() == 0) {
              last_clobber = call;
              last_store.clear();
            } else {
              last_store[call->aliasing()] = call;
            }
          } else {
            _memory_deps[inst] = nullptr;
          }

          #undef find_dep
        }
      }
      if (max_stack_args > 0) {
        _stack_offset_alloc.alloc_bytes(8 * max_stack_args);
      }
    }

    Reg vreg(RegClass reg_class = RegClass::X86_INT()) {
      size_t id = _vreg_info.size();
      _vreg_info.emplace_back();
      _vreg_info.back().reg_class = reg_class;
      return Reg::virt(id);
    }

    Reg vreg(Type type) { return vreg(reg_class(type)); }

    Reg fix_to_preg(Reg vreg, Reg preg) {
      assert(vreg.is_virtual());
      VRegInfo& info = _vreg_info[vreg.id()];
      assert(info.reg_class == reg_class(preg));
      info.fixed = preg;
      return vreg;
    }

    bool is_sext_imm32(Type type, uint64_t value) {
      if (type_size(type) == 8) {
        return (value >> 31) == 0 || (value >> 31) == 0x1ffffffffULL;
      }
      return true;
    }

    template <typename T>
    static bool is_sext_imm8(T value) {
      return value == (T) (int8_t) value;
    }

    static uint64_t sign_extend_imm(Const* constant) {
      switch (constant->type()) {
        case Type::Int8: return (uint64_t) (int64_t) (int8_t) constant->value();
        case Type::Int16: return (uint64_t) (int64_t) (int16_t) constant->value();
        case Type::Int32: return (uint64_t) (int64_t) (int32_t) constant->value();
        default: return constant->value();
      }
    }

    bool is_sext_imm32(Const* constant) {
      return is_sext_imm32(constant->type(), constant->value());
    }

    Reg vreg(Value* value) {
      if (dynmatch(Const, constant, value)) {
        Reg reg = vreg(value->type());
        switch (constant->type()) {
          case Type::Bool:
          case Type::Int8:
          case Type::Int16:
          case Type::Int32: _builder.mov32_imm(reg, constant->value()); break;
          case Type::Int64:
          case Type::Ptr:
            if (is_sext_imm32(constant)) {
              _builder.mov64_imm(reg, constant->value());
            } else {
              _builder.mov64_imm64(reg, constant->value());
            }
          break;
          case Type::Float32: {
            Reg tmp = vreg();
            _builder.mov32_imm(tmp, constant->value());
            _builder.movd(reg, tmp);
          }
          break;
          case Type::Float64: {
            Reg tmp = vreg();
            _builder.mov64_imm64(tmp, constant->value());
            _builder.movq(reg, tmp);
          }
          break;
          default:
            assert(false && "Unsupported constant type");
        }
        return reg;
      } else if (dynmatch(Poison, poison, value)) {
        Reg reg = vreg(poison->type());
        if (is_float(poison->type())) {
          Reg tmp = vreg();
          _builder.mov64_imm(tmp, uint64_t(0));
          _builder.movq(reg, tmp);
        } else {
          _builder.mov64_imm(reg, uint64_t(0));
        }
        return reg;
      } else if (dynmatch(Symbol, symbol, value)) {
        Reg reg = vreg();
        std::string name(symbol->symbol().data(), symbol->symbol().size());
        uint64_t value = _symbols.at(name);
        if (is_sext_imm32(symbol->type(), value)) {
          _builder.mov64_imm(reg, value);
        } else {
          _builder.mov64_imm64(reg, value);
        }
        return reg;
      } else if (value->is_named()) {
        NamedValue* named = (NamedValue*) value;
        if (_vregs.at(named).is_invalid()) {
          _vregs[named] = vreg(value->type());
        }
        return _vregs.at(named);
      } else {
        assert(false && "Unknown value");
        return Reg();
      }
    }

    void move(Reg dst, Reg src) {
      RegClass dst_class;
      if (dst.is_virtual()) {
        dst_class = _vreg_info[dst.id()].reg_class;
      } else {
        dst_class = reg_class(dst);
      }
      RegClass src_class;
      if (src.is_virtual()) {
        src_class = _vreg_info[src.id()].reg_class;
      } else {
        src_class = reg_class(src);
      }
      assert(dst_class == src_class);
      if (dst_class == RegClass::X86_FLOAT()) {
        _builder.movsd(dst, src);
      } else {
        _builder.mov64(dst, src);
      }
    }

    Inst* single_use(Value* value) const {
      if (!value->is_inst()) {
        return nullptr;
      }
      Inst* inst = static_cast<Inst*>(value);
      if (_use_counts.at(inst) != 1) {
        return nullptr;
      }
      return inst;
    }

    X86Inst::Mem build_add_mem(Type type, Value* a, Value* b) {
      Inst* lhs = single_use(a);
      if (!dynamic_cast<Const*>(b) && (dynamic_cast<ShlInst*>(lhs) || dynamic_cast<MulInst*>(lhs))) {
        std::swap(a, b);
      }
      X86Inst::Mem mem;
      if (dynmatch(Const, constant_b, b)) {
        if (is_sext_imm32(constant_b)) {
          mem = X86Inst::Mem(
            vreg(a),
            sign_extend_imm(constant_b)
          );
        }
      } else if (dynmatch(MulInst, mul, single_use(b))) {
        if (dynmatch(Const, constant_scale, mul->arg(1))) {
          if (constant_scale->value() == 2 ||
              constant_scale->value() == 4 ||
              constant_scale->value() == 8) {
            mem = X86Inst::Mem(
              vreg(a),
              constant_scale->value(),
              vreg(mul->arg(0)),
              0
            );
          }
        }
      } else if (dynmatch(ShlInst, shift, single_use(b))) {
        if (dynmatch(Const, amount, shift->arg(1))) {
          if (a->is_named() && type_size(type) >= 4 &&
              amount->value() >= 1 && amount->value() <= 3) {
            mem = X86Inst::Mem(vreg(a), size_t(1) << amount->value(), vreg(shift->arg(0)), 0);
          }
        }
      }

      if (mem.is_invalid()) {
        mem = X86Inst::Mem(
          vreg(a),
          1,
          vreg(b),
          0
        );
      }
      return mem;
    }

    void build_lea(Reg dst, Type type, X86Inst::Mem mem) {
      if (type_size(type) <= 4) {
        _builder.lea32(dst, mem);
      } else {
        _builder.lea64(dst, mem);
      }
    }

    void build_add(Reg dst, Type type, Value* a, Value* b) {
      build_lea(dst, type, build_add_mem(type, a, b));
    }

    void build_test(Value* cond) {
      assert(cond->type() == Type::Bool);
      Inst* pred = single_use(cond);
      if (dynmatch(AndInst, and_inst, pred)) {
        _builder.test8(vreg(and_inst->arg(0)), vreg(and_inst->arg(1)));
        return;
      } else if (dynmatch(XorInst, xor_inst, pred)) {
        _builder.cmp8(vreg(xor_inst->arg(0)), vreg(xor_inst->arg(1)));
        return;
      } else if (dynamic_cast<ResizeUInst*>(pred) || dynamic_cast<ResizeXInst*>(pred)) {
        if (dynmatch(ShrUInst, shift, single_use(pred->arg(0)))) {
          if (dynmatch(Const, amount, shift->arg(1))) {
            if (amount->value() < 32 && amount->value() < type_width(shift->arg(0)->type())) {
              _builder.test32_imm(vreg(shift->arg(0)), uint64_t(1) << amount->value());
              return;
            }
          }
        }
        _builder.test32_imm(vreg(pred->arg(0)), uint64_t(1));
        return;
      }
      _builder.test8_imm(vreg(cond), (uint64_t) 1);
    }

    void build_cmp_eq(Value* a, Value* b) {
      if (dynmatch(Const, zero, b)) {
        if (zero->value() == 0) {
          if (dynmatch(AndInst, masked, single_use(a))) {
            if (dynmatch(Const, mask, masked->arg(1))) {
              if (type_size(a->type()) <= 4) {
                _builder.test32_imm(vreg(masked->arg(0)), mask->value());
                return;
              } else if (is_sext_imm32(mask)) {
                _builder.test64_imm(vreg(masked->arg(0)), mask->value());
                return;
              }
            }
          }
        }
      }
      build_cmp(a, b);
    }

    void build_cmp(Value* a, Value* b) {
      if (is_float(a->type())) {
        Reg bits_a = vreg();
        Reg bits_b = vreg();
        _builder.movq_to_gp(bits_a, vreg(a));
        _builder.movq_to_gp(bits_b, vreg(b));
        if (a->type() == Type::Float32) {
          _builder.cmp32(bits_a, bits_b);
        } else {
          _builder.cmp64(bits_a, bits_b);
        }
        return;
      }

      if (dynmatch(Const, constant_b, b)) {
        if (is_sext_imm32(constant_b)) {
          switch (type_size(a->type())) {
            case 1: _builder.cmp8_imm(vreg(a), constant_b->value()); break;
            case 2: _builder.cmp16_imm(vreg(a), constant_b->value()); break;
            case 4: _builder.cmp32_imm(vreg(a), constant_b->value()); break;
            case 8: _builder.cmp64_imm(vreg(a), constant_b->value()); break;
            default: assert(false && "Unsupported comparison type");
          }
          return;
        }
      }

      switch (type_size(a->type())) {
        case 1: _builder.cmp8(vreg(a), vreg(b)); break;
        case 2: _builder.cmp16(vreg(a), vreg(b)); break;
        case 4: _builder.cmp32(vreg(a), vreg(b)); break;
        case 8: _builder.cmp64(vreg(a), vreg(b)); break;
        default: assert(false && "Unsupported comparison type");
      }
    }

    bool build_cmp_setcc(X86Inst::RM dst, Value* value) {
      if (dynmatch(EqInst, eq, value)) {
        build_cmp_eq(eq->arg(0), eq->arg(1));
        _builder.sete8(dst);
        return true;
      } else if (dynmatch(LtSInst, lt_s, value)) {
        build_cmp(lt_s->arg(0), lt_s->arg(1));
        _builder.setl8(dst);
        return true;
      } else if (dynmatch(LtUInst, lt_u, value)) {
        build_cmp(lt_u->arg(0), lt_u->arg(1));
        _builder.setb8(dst);
        return true;
      }
      return false;
    }

    void build_cmov(Reg res, Type type, Value* cond, Reg then) {
      if (Inst* pred_inst = single_use(cond)) {
        if (dynamic_cast<EqInst*>(pred_inst) ||
            dynamic_cast<LtSInst*>(pred_inst) ||
            dynamic_cast<LtUInst*>(pred_inst)) {
          if (dynamic_cast<EqInst*>(pred_inst)) {
            build_cmp_eq(pred_inst->arg(0), pred_inst->arg(1));
          } else {
            build_cmp(pred_inst->arg(0), pred_inst->arg(1));
          }
          if (dynamic_cast<EqInst*>(pred_inst)) {
            if (type_size(type) <= 4) {
              _builder.cmove32(res, then);
            } else {
              _builder.cmove64(res, then);
            }
          } else if (dynamic_cast<LtSInst*>(pred_inst)) {
            if (type_size(type) <= 4) {
              _builder.cmovl32(res, then);
            } else {
              _builder.cmovl64(res, then);
            }
          } else if (dynamic_cast<LtUInst*>(pred_inst)) {
            if (type_size(type) <= 4) {
              _builder.cmovb32(res, then);
            } else {
              _builder.cmovb64(res, then);
            }
          } else {
            assert(false);
          }
          return;
        }
      }
      
      build_test(cond);
      if (type_size(type) <= 4) {
        _builder.cmovnz32(res, then);
      } else {
        _builder.cmovnz64(res, then);
      }
    }

    std::pair<Value*, Value*> commutative_args(Inst* inst) {
      Value* a = inst->arg(0);
      Value* b = inst->arg(1);
      if (inst->is_commutative() && a->is_named() && b->is_named() &&
          !_vregs.at((NamedValue*) a).is_invalid() &&
          _vregs.at((NamedValue*) b).is_invalid()) {
        std::swap(a, b);
      }
      return {a, b};
    }

    X86Inst::Mem build_mem(Value* ptr, uint64_t offset) {
      if (dynmatch(AddPtrInst, add_ptr, single_use(ptr))) {
        X86Inst::Mem mem = build_add_mem(Type::Ptr, add_ptr->ptr(), add_ptr->offset());
        uint64_t disp = offset + (int64_t) mem.disp;
        if (is_sext_imm32(Type::Int64, disp)) {
          mem.disp = disp;
          return mem;
        }
      }
      if (is_sext_imm32(Type::Int64, offset)) {
        return X86Inst::Mem(vreg(ptr), offset);
      }
      Reg index = vreg();
      _builder.mov64_imm64(index, offset);
      return X86Inst::Mem(vreg(ptr), 1, index, 0);
    }

    void build_store(X86Inst::Mem mem, Value* value) {
      if (value->type() == Type::Bool && build_cmp_setcc(mem, single_use(value))) {
        return;
      }

      switch (value->type()) {
        case Type::Float32: _builder.movss_mem(mem, vreg(value)); return;
        case Type::Float64: _builder.movsd_mem(mem, vreg(value)); return;
        default:
          break;
      }

      if (dynmatch(Const, constant_value, value)) {
        switch (type_size(value->type())) {
          case 1: _builder.mov8_imm(mem, constant_value->value()); return;
          case 2: _builder.mov16_imm(mem, constant_value->value()); return;
          case 4: _builder.mov32_imm(mem, constant_value->value()); return;
          case 8:
            if (is_sext_imm32(constant_value)) {
              _builder.mov64_imm(mem, constant_value->value());
              return;
            }
          break;
          default:
            assert(false && "Unsupported store type");
        }
      }

      switch (type_size(value->type())) {
        case 1: _builder.mov8_mem(mem, vreg(value)); break;
        case 2: _builder.mov16_mem(mem, vreg(value)); break;
        case 4: _builder.mov32_mem(mem, vreg(value)); break;
        case 8: _builder.mov64_mem(mem, vreg(value)); break;
        default:
          assert(false && "Unsupported store type");
      }
    }

    void isel(Inst* inst, Block* block) {
      if (dynmatch(ReentryPointInst, reentry_point, inst)) {
        X86ReentryPointData* data = new (_allocator.alloc<X86ReentryPointData>()) X86ReentryPointData();
        data->index = _reentry_points.size();
        data->args = _builder.alloc_regs(reentry_point->arg_count());
        for (size_t it = 0; it < reentry_point->arg_count(); it++) {
          data->args[it] = vreg(reentry_point->arg(it));
        }
        _reentry_points.push_back(ReentryPointRecord{reentry_point, {}, 0});
        _builder.reentry_point_marker(data);
      } else if (dynmatch(FreezeInst, freeze, inst)) {
        move(vreg(inst), vreg(freeze->arg(0)));
        if (freeze->type() == Type::Bool) {
          _builder.and32_imm(vreg(inst), uint64_t(1));
        }
      } else if (dynmatch(PromoteInst, promote, inst)) {
        move(vreg(inst), vreg(promote->arg(0)));
      } else if (dynmatch(AssumeConstInst, assume_const, inst)) {
        move(vreg(inst), vreg(assume_const->arg(0)));
      } else if (dynmatch(BitCastInst, bit_cast, inst)) {
        if (is_float(bit_cast->type()) == is_float(bit_cast->arg(0)->type())) {
          move(vreg(inst), vreg(bit_cast->arg(0)));
        } else if (is_float(bit_cast->type())) {
          _builder.movq(vreg(inst), vreg(bit_cast->arg(0)));
        } else {
          _builder.movq_to_gp(vreg(inst), vreg(bit_cast->arg(0)));
        }
      } else if (dynmatch(SelectInst, select, inst)) {
        if (is_float(select->type())) {
          Reg res = vreg();
          Reg then = vreg();
          _builder.movq_to_gp(res, vreg(select->arg(2)));
          _builder.movq_to_gp(then, vreg(select->arg(1)));
          build_cmov(res, select->type(), select->cond(), then);
          _builder.movq(vreg(inst), res);
        } else {
          _builder.mov64(vreg(inst), vreg(select->arg(2)));
          build_cmov(vreg(inst), select->type(), select->cond(), vreg(select->arg(1)));
        }
      } else if (dynamic_cast<ResizeUInst*>(inst) ||
                 (inst->type() == Type::Bool &&
                  (dynamic_cast<ResizeSInst*>(inst) || dynamic_cast<ResizeXInst*>(inst)))) {
        if (inst->type() == Type::Bool) {
          _builder.mov64(vreg(inst), vreg(inst->arg(0)));
          if (inst->arg(0)->type() != Type::Bool) {
            _builder.and32_imm(vreg(inst), (uint64_t) 1);
          }
        } else {
          switch (type_size(inst->arg(0)->type())) {
            case 1: _builder.movzx8to64(vreg(inst), vreg(inst->arg(0))); break;
            case 2: _builder.movzx16to64(vreg(inst), vreg(inst->arg(0))); break;
            case 4: _builder.mov32(vreg(inst), vreg(inst->arg(0))); break;
            case 8: _builder.mov64(vreg(inst), vreg(inst->arg(0))); break;
            default:
              assert(false && "Unsupported resize type");
          }
        }
      } else if (dynmatch(ResizeSInst, resize_s, inst)) {
        if (resize_s->arg(0)->type() == Type::Bool) {
          _builder.movzx8to64(vreg(inst), vreg(resize_s->arg(0)));
          _builder.neg64(vreg(inst));
        } else {
          switch (type_size(resize_s->arg(0)->type())) {
            case 1: _builder.movsx8to64(vreg(inst), vreg(resize_s->arg(0))); break;
            case 2: _builder.movsx16to64(vreg(inst), vreg(resize_s->arg(0))); break;
            case 4: _builder.movsx32to64(vreg(inst), vreg(resize_s->arg(0))); break;
            case 8: _builder.mov64(vreg(inst), vreg(resize_s->arg(0))); break;
            default:
              assert(false && "Unsupported resize type");
          }
        }
      } else if (dynmatch(ResizeXInst, resize_x, inst)) {
        _builder.mov64(vreg(inst), vreg(resize_x->arg(0)));
      } else if (dynmatch(ResizeFInst, resize_f, inst)) {
        if (resize_f->type() == resize_f->arg(0)->type()) {
          move(vreg(inst), vreg(resize_f->arg(0)));
        } else {
          switch (resize_f->type()) {
            case Type::Float32: _builder.cvtsd2ss(vreg(inst), vreg(resize_f->arg(0))); break;
            case Type::Float64: _builder.cvtss2sd(vreg(inst), vreg(resize_f->arg(0))); break;
            default:
              assert(false && "Unsupported resize_f type");
          }
        }
      } else if (dynmatch(IntToFloatSInst, int_to_float_s, inst)) {
        Reg src = vreg();
        switch (type_size(int_to_float_s->arg(0)->type())) {
          case 1: _builder.movsx8to64(src, vreg(int_to_float_s->arg(0))); break;
          case 2: _builder.movsx16to64(src, vreg(int_to_float_s->arg(0))); break;
          case 4: _builder.movsx32to64(src, vreg(int_to_float_s->arg(0))); break;
          case 8: src = vreg(int_to_float_s->arg(0)); break;
          default:
            assert(false && "Unsupported int_to_float_s source type");
        }
        switch (int_to_float_s->type()) {
          case Type::Float32: _builder.cvtsi2ss(vreg(inst), src); break;
          case Type::Float64: _builder.cvtsi2sd(vreg(inst), src); break;
          default:
            assert(false && "Unsupported int_to_float_s type");
        }
      } else if (dynmatch(FloatToIntSInst, float_to_int_s, inst)) {
        switch (float_to_int_s->arg(0)->type()) {
          case Type::Float32: _builder.cvttss2si(vreg(inst), vreg(float_to_int_s->arg(0))); break;
          case Type::Float64: _builder.cvttsd2si(vreg(inst), vreg(float_to_int_s->arg(0))); break;
          default:
            assert(false && "Unsupported float_to_int_s source type");
        }
      } else if (dynmatch(LoadInst, load, inst)) {
        X86Inst::Mem mem = build_mem(load->arg(0), load->offset());
        switch (load->type()) {
          case Type::Bool:
          case Type::Int8: _builder.movzx8to64(vreg(inst), mem); break;
          case Type::Int16: _builder.movzx16to64(vreg(inst), mem); break;
          case Type::Int32: _builder.mov32(vreg(inst), mem); break;
          case Type::Ptr:
          case Type::Int64: _builder.mov64(vreg(inst), mem); break;
          case Type::Float32: _builder.movss(vreg(inst), mem); break;
          case Type::Float64: _builder.movsd(vreg(inst), mem); break;
          default:
            assert(false && "Unsupported load type");
        }
      } else if (dynmatch(CondLoadInst, load, inst)) {
        X86Inst::Mem mem = build_mem(load->ptr(), load->offset());
        Reg enable = vreg(load->enable());
        switch (load->type()) {
          case Type::Bool:
          case Type::Int8: _builder.cond_movzx8to64(vreg(inst), enable, mem); break;
          case Type::Int16: _builder.cond_movzx16to64(vreg(inst), enable, mem); break;
          case Type::Int32: _builder.cond_mov32(vreg(inst), enable, mem); break;
          case Type::Ptr:
          case Type::Int64: _builder.cond_mov64(vreg(inst), enable, mem); break;
          case Type::Float32: _builder.cond_movss(vreg(inst), enable, mem); break;
          case Type::Float64: _builder.cond_movsd(vreg(inst), enable, mem); break;
          default:
            assert(false && "Unsupported load type");
        }
      } else if (dynmatch(CondStoreInst, store, inst)) {
        X86Inst::Mem mem = build_mem(store->ptr(), store->offset());
        Reg value = vreg(store->value());
        Reg enable = vreg(store->enable());
        switch (store->value()->type()) {
          case Type::Bool:
          case Type::Int8: _builder.cond_mov8_mem(mem, value, enable); break;
          case Type::Int16: _builder.cond_mov16_mem(mem, value, enable); break;
          case Type::Int32: _builder.cond_mov32_mem(mem, value, enable); break;
          case Type::Ptr:
          case Type::Int64: _builder.cond_mov64_mem(mem, value, enable); break;
          case Type::Float32: _builder.cond_movss_mem(mem, value, enable); break;
          case Type::Float64: _builder.cond_movsd_mem(mem, value, enable); break;
          default:
            assert(false && "Unsupported store type");
        }
      } else if (dynmatch(StoreInst, store, inst)) {
        X86Inst::Mem mem = build_mem(store->arg(0), store->offset());
        if (dynmatch(AddInst, add, single_use(store->arg(1))); add && !store->is_volatile()) {
          LoadInst* load_arg = nullptr;
          Value* other_arg = nullptr;

          #define find_load(load_index, other_index) \
            if (dynmatch(LoadInst, load, single_use(add->arg(load_index)))) { \
              bool exact_aliasing_matches = load->aliasing() == store->aliasing() && load->aliasing() < 0; \
              bool ptr_offset_matches = load->arg(0) == store->arg(0) && load->offset() == store->offset(); \
              if (!load->is_volatile() && _memory_deps.at(load) == _memory_deps.at(store) && (exact_aliasing_matches || ptr_offset_matches)) { \
                load_arg = load; \
                other_arg = add->arg(other_index); \
              } \
            }
          
          find_load(0, 1);
          find_load(1, 0);

          #undef find_load

          if (load_arg) {
            switch (type_size(store->arg(1)->type())) {
              case 1: _builder.add8_mem(mem, vreg(other_arg)); return;
              case 2: _builder.add16_mem(mem, vreg(other_arg)); return;
              case 4: _builder.add32_mem(mem, vreg(other_arg)); return;
              case 8: _builder.add64_mem(mem, vreg(other_arg)); return;
              default:
                assert(false && "Unsupported store type");
            }
          }
        }

        build_store(mem, store->value());
      } else if (dynmatch(AllocaInst, alloca, inst)) {
        size_t offset = _stack_offset_alloc.alloc_bytes(alloca->size(), alloca->align());
        Reg rsp = fix_to_preg(vreg(), Reg::X86_RSP());
        _builder.lea64(vreg(inst), X86Inst::Mem(rsp, (int32_t) offset));
      } else if (dynmatch(AddPtrInst, add_ptr, inst)) {
        build_add(vreg(inst), inst->type(), add_ptr->ptr(), add_ptr->offset());
      } else if (dynmatch(AddInst, add, inst)) {
        build_add(vreg(inst), inst->type(), add->arg(0), add->arg(1));
      } else if (dynmatch(SubInst, sub, inst)) {
        _builder.mov64(vreg(inst), vreg(sub->arg(0)));

        if (dynmatch(Const, constant_b, sub->arg(1))) {
          if (is_sext_imm32(constant_b)) {
            _builder.sub64_imm(vreg(inst), sign_extend_imm(constant_b));
            return;
          }
        }

        _builder.sub64(vreg(inst), vreg(sub->arg(1)));
      } else if (dynmatch(MulHighUInst, mul, inst)) {
        if (mul->type() != Type::Int64) {
          Reg a = vreg();
          Reg b = vreg();
          switch (mul->type()) {
            case Type::Int8:
              _builder.movzx8to64(a, vreg(mul->arg(0)));
              _builder.movzx8to64(b, vreg(mul->arg(1)));
              break;
            case Type::Int16:
              _builder.movzx16to64(a, vreg(mul->arg(0)));
              _builder.movzx16to64(b, vreg(mul->arg(1)));
              break;
            case Type::Int32:
              _builder.mov32(a, vreg(mul->arg(0)));
              _builder.mov32(b, vreg(mul->arg(1)));
              break;
            default:
              assert(false && "Unsupported multiply type");
          }
          _builder.mov64(vreg(inst), a);
          _builder.imul64(vreg(inst), b);
          _builder.shr64_imm(vreg(inst), type_width(mul->type()));
          return;
        }

        Reg rdx = fix_to_preg(vreg(), Reg::X86_RDX());
        Reg rax = fix_to_preg(vreg(), Reg::X86_RAX());
        _builder.mov64_imm(rdx, (uint64_t) 0);
        _builder.mov64(rax, vreg(mul->arg(0)));
        _builder.mul64(vreg(mul->arg(1)));
        _builder.mov64(vreg(inst), rdx);
        _builder.pseudo_use(rax);
      } else if (dynmatch(MulInst, mul, inst)) {
        if (dynmatch(Const, constant_b, mul->arg(1))) {
          uint64_t value = constant_b->value();
          if (value == 3 || value == 5 || value == 9) {
            Reg a = vreg(mul->arg(0));
            build_lea(vreg(inst), inst->type(), X86Inst::Mem(a, value - 1, a, 0));
            return;
          } else if (is_sext_imm32(constant_b)) {
            _builder.imul64_imm(vreg(inst), vreg(mul->arg(0)), sign_extend_imm(constant_b));
            return;
          }
        }

        auto [a, b] = commutative_args(inst);
        _builder.mov64(vreg(inst), vreg(a));
        _builder.imul64(vreg(inst), vreg(b));
      } else if (dynamic_cast<DivUInst*>(inst) ||
                 dynamic_cast<ModUInst*>(inst) ||
                 dynamic_cast<DivSInst*>(inst) ||
                 dynamic_cast<ModSInst*>(inst)) {

        Reg rdx = fix_to_preg(vreg(), Reg::X86_RDX());
        Reg rax = fix_to_preg(vreg(), Reg::X86_RAX());

        bool is_signed = dynamic_cast<DivSInst*>(inst) || dynamic_cast<ModSInst*>(inst);
        Reg divisor;
        if (inst->type() == Type::Int8) {
          if (is_signed) {
            _builder.movsx8to64(rax, vreg(inst->arg(0)));
          } else {
            _builder.movzx8to64(rax, vreg(inst->arg(0)));
          }

          divisor = vreg();
          if (dynmatch(Const, constant_b, inst->arg(1))) {
            uint64_t value = constant_b->value();
            if (is_signed) {
              value = sign_extend_imm(constant_b);
            }
            _builder.mov16_imm(divisor, value);
          } else if (is_signed) {
            _builder.movsx8to64(divisor, vreg(inst->arg(1)));
          } else {
            _builder.movzx8to64(divisor, vreg(inst->arg(1)));
          }
        } else {
          _builder.mov64(rax, vreg(inst->arg(0)));
          divisor = vreg(inst->arg(1));
        }

        if (is_signed) {
          switch (inst->type()) {
            case Type::Int8:
            case Type::Int16:
              _builder.cwd(rdx);
              _builder.idiv16(divisor);
            break;
            case Type::Int32:
              _builder.cdq(rdx);
              _builder.idiv32(divisor);
            break;
            case Type::Int64:
              _builder.cqo(rdx);
              _builder.idiv64(divisor);
            break;
            default: assert(false && "Unsupported type");
          }
        } else {
          _builder.mov64_imm(rdx, (uint64_t) 0);
          switch (inst->type()) {
            case Type::Int8:
            case Type::Int16: _builder.div16(divisor); break;
            case Type::Int32: _builder.div32(divisor); break;
            case Type::Int64: _builder.div64(divisor); break;
            default: assert(false && "Unsupported type");
          }
        }

        if (dynamic_cast<ModUInst*>(inst) || dynamic_cast<ModSInst*>(inst)) {
          _builder.mov64(vreg(inst), rdx);
          _builder.pseudo_use(rax);
        } else {
          _builder.mov64(vreg(inst), rax);
          _builder.pseudo_use(rdx);
        }
      } else if (dynmatch(AndInst, and_inst, inst)) {
        auto [a, b] = commutative_args(inst);
        if (__builtin_cpu_supports("bmi")) {
          if (dynamic_cast<Const*>(a) || is_not(single_use(b))) {
            std::swap(a, b);
          }
          if (XorInst* inversion = is_not(single_use(a))) {
            if (inst->type() == Type::Int64) {
              _builder.andn64(vreg(inst), vreg(inversion->arg(0)), vreg(b));
            } else {
              _builder.andn32(vreg(inst), vreg(inversion->arg(0)), vreg(b));
            }
            return;
          }
        }

        if (dynmatch(Const, constant_b, b)) {
          Inst* shift = single_use(a);
          uint64_t mask = constant_b->value();
          if (__builtin_cpu_supports("bmi") && mask && (mask & (mask + 1)) == 0 &&
              (dynamic_cast<ShrUInst*>(shift) || dynamic_cast<ShrSInst*>(shift)) &&
              _vregs.at(shift).is_invalid()) {
            if (dynmatch(Const, amount, shift->arg(1))) {
              size_t width = type_width(inst->type());
              size_t start = amount->value();
              size_t length = __builtin_popcountll(mask);
              if (start > 0 && start < width &&
                  (dynamic_cast<ShrUInst*>(shift) || length <= width - start)) {
                Reg control = vreg();
                _builder.mov32_imm(control, start | (std::min(length, width - start) << 8));
                if (inst->type() == Type::Int64) {
                  _builder.bextr64(vreg(inst), control, vreg(shift->arg(0)));
                } else {
                  _builder.bextr32(vreg(inst), control, vreg(shift->arg(0)));
                }
                return;
              }
            }
          }
          if (is_sext_imm32(constant_b)) {
            _builder.mov64(vreg(inst), vreg(a));
            if (type_size(inst->type()) == 8) {
              _builder.and64_imm(vreg(inst), sign_extend_imm(constant_b));
            } else {
              _builder.and32_imm(vreg(inst), sign_extend_imm(constant_b));
            }
            return;
          }
        }

        _builder.mov64(vreg(inst), vreg(a));
        if (type_size(inst->type()) == 8) {
          _builder.and64(vreg(inst), vreg(b));
        } else {
          _builder.and32(vreg(inst), vreg(b));
        }
      } else if (dynmatch(OrInst, or_inst, inst)) {
        auto [a, b] = commutative_args(inst);
        _builder.mov64(vreg(inst), vreg(a));

        if (dynmatch(Const, constant_b, b)) {
          if (is_sext_imm32(constant_b)) {
            if (type_size(inst->type()) == 8) {
              _builder.or64_imm(vreg(inst), sign_extend_imm(constant_b));
            } else {
              _builder.or32_imm(vreg(inst), sign_extend_imm(constant_b));
            }
            return;
          }
        }

        if (type_size(inst->type()) == 8) {
          _builder.or64(vreg(inst), vreg(b));
        } else {
          _builder.or32(vreg(inst), vreg(b));
        }
      } else if (dynmatch(XorInst, xor_inst, inst)) {
        auto [a, b] = commutative_args(inst);
        _builder.mov64(vreg(inst), vreg(a));

        if (dynmatch(Const, constant_b, b)) {
          if (is_sext_imm32(constant_b)) {
            if (type_size(inst->type()) == 8) {
              _builder.xor64_imm(vreg(inst), sign_extend_imm(constant_b));
            } else {
              _builder.xor32_imm(vreg(inst), sign_extend_imm(constant_b));
            }
            return;
          }
        }

        if (type_size(inst->type()) == 8) {
          _builder.xor64(vreg(inst), vreg(b));
        } else {
          _builder.xor32(vreg(inst), vreg(b));
        }
      } else if (dynmatch(ShlInst, shl, inst)) {
        _builder.mov64(vreg(inst), vreg(shl->arg(0)));

        if (dynmatch(Const, constant_b, shl->arg(1))) {
          if (type_size(inst->type()) <= 4) {
            _builder.shl32_imm(vreg(inst), constant_b->value());
          } else {
            _builder.shl64_imm(vreg(inst), constant_b->value());
          }
          return;
        }

        Reg rcx = fix_to_preg(vreg(), Reg::X86_RCX());
        _builder.mov64(rcx, vreg(shl->arg(1)));
        if (type_size(inst->type()) <= 4) {
          _builder.shl32(vreg(inst));
        } else {
          _builder.shl64(vreg(inst));
        }
        _builder.pseudo_use(rcx);
      } else if (dynamic_cast<RotLInst*>(inst) || dynamic_cast<RotRInst*>(inst)) {
        bool left = dynamic_cast<RotLInst*>(inst);
        Reg dst = vreg(inst);
        _builder.mov64(dst, vreg(inst->arg(0)));
        if (dynmatch(Const, count, inst->arg(1))) {
          uint8_t amount = count->value() & (type_width(inst->type()) - 1);
          switch (inst->type()) {
            case Type::Int8: left ? _builder.rol8_imm(dst, amount) : _builder.ror8_imm(dst, amount); break;
            case Type::Int16: left ? _builder.rol16_imm(dst, amount) : _builder.ror16_imm(dst, amount); break;
            case Type::Int32: left ? _builder.rol32_imm(dst, amount) : _builder.ror32_imm(dst, amount); break;
            case Type::Int64: left ? _builder.rol64_imm(dst, amount) : _builder.ror64_imm(dst, amount); break;
            default: assert(false);
          }
          return;
        }
        Reg rcx = fix_to_preg(vreg(), Reg::X86_RCX());
        _builder.mov64(rcx, vreg(inst->arg(1)));
        switch (inst->type()) {
          case Type::Int8: left ? _builder.rol8(dst) : _builder.ror8(dst); break;
          case Type::Int16: left ? _builder.rol16(dst) : _builder.ror16(dst); break;
          case Type::Int32: left ? _builder.rol32(dst) : _builder.ror32(dst); break;
          case Type::Int64: left ? _builder.rol64(dst) : _builder.ror64(dst); break;
          default: assert(false);
        }
        _builder.pseudo_use(rcx);
      } else if (dynmatch(ShrUInst, shr_u, inst)) {
        _builder.mov64(vreg(inst), vreg(shr_u->arg(0)));

        if (dynmatch(Const, constant_b, shr_u->arg(1))) {
          switch (type_size(shr_u->arg(0)->type())) {
            case 1: _builder.shr8_imm(vreg(inst), constant_b->value()); break;
            case 2: _builder.shr16_imm(vreg(inst), constant_b->value()); break;
            case 4: _builder.shr32_imm(vreg(inst), constant_b->value()); break;
            case 8: _builder.shr64_imm(vreg(inst), constant_b->value()); break;
            default: assert(false && "Unsupported type");
          }
          return;
        }
        Reg rcx = fix_to_preg(vreg(), Reg::X86_RCX());
        _builder.mov64(rcx, vreg(shr_u->arg(1)));
        switch (type_size(shr_u->arg(0)->type())) {
          case 1: _builder.shr8(vreg(inst)); break;
          case 2: _builder.shr16(vreg(inst)); break;
          case 4: _builder.shr32(vreg(inst)); break;
          case 8: _builder.shr64(vreg(inst)); break;
          default: assert(false && "Unsupported type");
        }
        _builder.pseudo_use(rcx);
      } else if (dynmatch(ShrSInst, shr_s, inst)) {
        if (__builtin_cpu_supports("bmi2") && !dynamic_cast<Const*>(shr_s->arg(1))) {
          if (inst->type() == Type::Int32) {
            _builder.sarx32(vreg(inst), vreg(shr_s->arg(1)), vreg(shr_s->arg(0)));
            return;
          } else if (inst->type() == Type::Int64) {
            _builder.sarx64(vreg(inst), vreg(shr_s->arg(1)), vreg(shr_s->arg(0)));
            return;
          }
        }
        _builder.mov64(vreg(inst), vreg(shr_s->arg(0)));

        if (dynmatch(Const, constant_b, shr_s->arg(1))) {
          switch (type_size(shr_s->arg(0)->type())) {
            case 1: _builder.sar8_imm(vreg(inst), constant_b->value()); break;
            case 2: _builder.sar16_imm(vreg(inst), constant_b->value()); break;
            case 4: _builder.sar32_imm(vreg(inst), constant_b->value()); break;
            case 8: _builder.sar64_imm(vreg(inst), constant_b->value()); break;
            default: assert(false && "Unsupported type");
          }
          return;
        }

        Reg rcx = fix_to_preg(vreg(), Reg::X86_RCX());
        _builder.mov64(rcx, vreg(shr_s->arg(1)));
        switch (type_size(shr_s->arg(0)->type())) {
          case 1: _builder.sar8(vreg(inst)); break;
          case 2: _builder.sar16(vreg(inst)); break;
          case 4: _builder.sar32(vreg(inst)); break;
          case 8: _builder.sar64(vreg(inst)); break;
          default: assert(false && "Unsupported type");
        }
        _builder.pseudo_use(rcx);
      } else if (dynamic_cast<EqInst*>(inst) ||
                 dynamic_cast<LtSInst*>(inst) ||
                 dynamic_cast<LtUInst*>(inst)) {
        build_cmp_setcc(vreg(inst), inst);
      } else if (dynmatch(BitReverseInst, bit_reverse, inst)) {
        Reg result = vreg(inst);
        size_t width = type_width(inst->type());
        _builder.mov64(result, vreg(bit_reverse->arg(0)));
        if (width == 64) {
          _builder.bswap64(result);
        } else if (width > 8) {
          _builder.bswap32(result);
          if (width < 32) {
            _builder.shr32_imm(result, 32 - width);
          }
        }
        for (auto [shift, mask] : {std::pair<size_t, uint64_t>{4, 0x0f0f0f0f0f0f0f0full},
                                  {2, 0x3333333333333333ull},
                                  {1, 0x5555555555555555ull}}) {
          mask &= type_mask(inst->type());
          Reg other = vreg();
          _builder.mov64(other, result);
          _builder.shr64_imm(result, shift);
          if (width == 64) {
            Reg mask_reg = vreg();
            _builder.mov64_imm64(mask_reg, mask);
            _builder.and64(result, mask_reg);
            _builder.and64(other, mask_reg);
          } else {
            _builder.and64_imm(result, mask);
            _builder.and64_imm(other, mask);
          }
          if (shift <= 2) {
            if (width <= 32) {
              _builder.lea32(result, X86Inst::Mem(result, size_t(1) << shift, other, 0));
            } else {
              _builder.lea64(result, X86Inst::Mem(result, size_t(1) << shift, other, 0));
            }
          } else {
            if (width <= 32) {
              _builder.shl32_imm(other, shift);
            } else {
              _builder.shl64_imm(other, shift);
            }
            _builder.or64(result, other);
          }
        }
      } else if (dynmatch(ClzInst, clz, inst)) {
        Reg input = vreg(clz->arg(0));
        if (type_size(clz->type()) < 8) {
          input = vreg();
          switch (type_size(clz->type())) {
            case 1: _builder.movzx8to64(input, vreg(clz->arg(0))); break;
            case 2: _builder.movzx16to64(input, vreg(clz->arg(0))); break;
            case 4: _builder.mov32(input, vreg(clz->arg(0))); break;
          }
        }
        Reg index = vreg();
        Reg zero_index = vreg();
        _builder.mov64_imm(zero_index, uint64_t(-1));
        _builder.bsr64(index, input);
        _builder.cmove64(index, zero_index);
        _builder.mov64_imm(vreg(inst), type_width(clz->type()) - 1);
        _builder.sub64(vreg(inst), index);
      } else if (dynmatch(PopcountInst, popcount, inst)) {
        switch (type_size(popcount->type())) {
          case 1: {
            Reg zext = vreg();
            _builder.movzx8to64(zext, vreg(popcount->arg(0)));
            _builder.popcnt32(vreg(inst), zext);
          }
          break;
          case 2: _builder.popcnt16(vreg(inst), vreg(popcount->arg(0))); break;
          case 4: _builder.popcnt32(vreg(inst), vreg(popcount->arg(0))); break;
          case 8: _builder.popcnt64(vreg(inst), vreg(popcount->arg(0))); break;
          default:
            assert(false && "Unsupported popcount type");
        }
      } else if (dynmatch(AddFInst, add_f, inst)) {
        switch (add_f->type()) {
          case Type::Float32:
            _builder.movss(vreg(inst), vreg(add_f->arg(0)));
            _builder.addss(vreg(inst), vreg(add_f->arg(1)));
          break;
          case Type::Float64:
            _builder.movsd(vreg(inst), vreg(add_f->arg(0)));
            _builder.addsd(vreg(inst), vreg(add_f->arg(1)));
          break;
          default:
            assert(false && "Unsupported addf type");
        }
      } else if (dynmatch(SubFInst, sub_f, inst)) {
        switch (sub_f->type()) {
          case Type::Float32:
            _builder.movss(vreg(inst), vreg(sub_f->arg(0)));
            _builder.subss(vreg(inst), vreg(sub_f->arg(1)));
          break;
          case Type::Float64:
            _builder.movsd(vreg(inst), vreg(sub_f->arg(0)));
            _builder.subsd(vreg(inst), vreg(sub_f->arg(1)));
          break;
          default:
            assert(false && "Unsupported subf type");
        }
      } else if (dynmatch(MulFInst, mul_f, inst)) {
        switch (mul_f->type()) {
          case Type::Float32:
            _builder.movss(vreg(inst), vreg(mul_f->arg(0)));
            _builder.mulss(vreg(inst), vreg(mul_f->arg(1)));
          break;
          case Type::Float64:
            _builder.movsd(vreg(inst), vreg(mul_f->arg(0)));
            _builder.mulsd(vreg(inst), vreg(mul_f->arg(1)));
          break;
          default:
            assert(false && "Unsupported mulf type");
        }
      } else if (dynmatch(DivFInst, div_f, inst)) {
        switch (div_f->type()) {
          case Type::Float32:
            _builder.movss(vreg(inst), vreg(div_f->arg(0)));
            _builder.divss(vreg(inst), vreg(div_f->arg(1)));
          break;
          case Type::Float64:
            _builder.movsd(vreg(inst), vreg(div_f->arg(0)));
            _builder.divsd(vreg(inst), vreg(div_f->arg(1)));
          break;
          default:
            assert(false && "Unsupported divf type");
        }
      } else if (dynmatch(LtFOInst, lt_f_o, inst)) {
        switch (lt_f_o->arg(0)->type()) {
          case Type::Float32: _builder.ucomiss(vreg(lt_f_o->arg(1)), vreg(lt_f_o->arg(0))); break;
          case Type::Float64: _builder.ucomisd(vreg(lt_f_o->arg(1)), vreg(lt_f_o->arg(0))); break;
          default: assert(false && "Unsupported LtFO type");
        }
        _builder.seta8(vreg(inst)); // cf=0 & zf=0 <=> !unordered(a, b) & b > a <=> b >_o a <=> a <_o b
      } else if (dynmatch(LtFUInst, lt_f_u, inst)) {
        switch (lt_f_u->arg(0)->type()) {
          case Type::Float32: _builder.ucomiss(vreg(lt_f_u->arg(0)), vreg(lt_f_u->arg(1))); break;
          case Type::Float64: _builder.ucomisd(vreg(lt_f_u->arg(0)), vreg(lt_f_u->arg(1))); break;
          default: assert(false && "Unsupported LtFU type");
        }
        _builder.setb8(vreg(inst)); // cf=1 <=> unordered(a, b) | (a < b)
      } else if (dynmatch(CallInst, call, inst)) {
        if (call->callee() == Intrinsic::write_closure) {
          if (call->arg_count() > 2) {
            Reg closure = vreg(call->arg(1));
            size_t size = 0;
            for (size_t it = 2; it < call->arg_count(); it++) {
              Value* value = call->arg(it);
              size_t offset = add_record_field(size, value->type());
              build_store(X86Inst::Mem(closure, offset), value);
            }
          }
          return;
        }

        CallConvInfo info(call->call_conv());

        assert(call->arg_count() >= 1);

        size_t stack_args = stack_arg_count(call);
        assert(stack_args == 0 || !call->flags().has(CallFlags::MustTail));
        lwir::Span<Reg> args = _builder.alloc_regs(call->args().size() - 1 - stack_args);
        size_t arg_index = 0;
        size_t stack_index = 0;
        size_t int_index = 0;
        size_t float_index = 0;
        for (size_t it = 1; it < call->args().size(); it++) {
          Type type = call->arg(it)->type();
          Reg preg;
          if (is_float(type) ? float_index == info.float_arg_count() : int_index == info.int_arg_count()) {
            X86Inst::Mem mem(fix_to_preg(vreg(), Reg::X86_RSP()), (int32_t) (8 * stack_index++));
            if (type_size(type) < 4) {
              Reg arg_reg = vreg(type);
              move_call_arg(arg_reg, call->arg(it));
              _builder.mov32_mem(mem, arg_reg);
            } else {
              build_store(mem, call->arg(it));
            }
            continue;
          }
          if (is_float(type)) {
            preg = info.float_arg(float_index++);
          } else {
            preg = info.int_arg(int_index++);
          }
          Reg arg_reg = fix_to_preg(vreg(type), preg);
          move_call_arg(arg_reg, call->arg(it));
          args[arg_index++] = arg_reg;
        }

        RegClass ret_class = reg_class(call->type());
        Reg ret_reg = fix_to_preg(vreg(call->type()), info.ret(ret_class));
        Reg callee_reg = fix_to_preg(vreg(), Reg::X86_R10());
        if (dynmatch(Intrinsic, intrinsic, call->callee())) {
          uint64_t target = 0;
          if (intrinsic == Intrinsic::memset) {
            target = (uint64_t) (uintptr_t) &intrinsic_memset;
          } else if (intrinsic == Intrinsic::memcpy) {
            target = (uint64_t) (uintptr_t) &intrinsic_memcpy;
          } else {
            assert(false && "Unsupported intrinsic");
          }
          _builder.mov64_imm64(callee_reg, target);
        } else {
          _builder.mov64(callee_reg, vreg(call->callee()));
        }
        X86Inst* call_inst = _builder.call(callee_reg, ret_reg, call->call_conv(), args);
        if (call->flags().has(CallFlags::MustTail)) {
          call_inst->set_kind(X86Inst::Kind::TailJump);
        }

        if (call->type() != Type::Void) {
          move(vreg(call), ret_reg);
        }

        _stack_offset_alloc.require_alignment(16);
      } else if (dynmatch(BranchInst, branch, inst)) {
        Value* cond = branch->cond();
        Block* true_block = branch->true_block();
        Block* false_block = branch->false_block();
        if (XorInst* inversion = is_not(single_use(cond))) {
          cond = inversion->arg(0);
          std::swap(true_block, false_block);
        }

        if (Inst* pred_inst = single_use(cond)) {
          if (dynamic_cast<EqInst*>(pred_inst) ||
              dynamic_cast<LtSInst*>(pred_inst) ||
              dynamic_cast<LtUInst*>(pred_inst)) {
            bool is_negated = false;
            if (true_block->name() == block->name() + 1) {
              std::swap(true_block, false_block);
              is_negated = true;
            }

            if (dynamic_cast<EqInst*>(pred_inst)) {
              build_cmp_eq(pred_inst->arg(0), pred_inst->arg(1));
            } else {
              build_cmp(pred_inst->arg(0), pred_inst->arg(1));
            }
            if (dynamic_cast<EqInst*>(pred_inst)) {
              if (is_negated) {
                _builder.jne(_blocks[true_block->name()]);
              } else {
                _builder.je(_blocks[true_block->name()]);
              }
            } else if (dynamic_cast<LtSInst*>(pred_inst)) {
              if (is_negated) {
                _builder.jge(_blocks[true_block->name()]);
              } else {
                _builder.jl(_blocks[true_block->name()]);
              }
            } else if (dynamic_cast<LtUInst*>(pred_inst)) {
              if (is_negated) {
                _builder.jae(_blocks[true_block->name()]);
              } else {
                _builder.jb(_blocks[true_block->name()]);
              }
            } else {
              assert(false);
            }
            _builder.jmp(_blocks[false_block->name()]);
            return;
          }
        }

        build_test(cond);
        _builder.jne(_blocks[true_block->name()]);
        _builder.jmp(_blocks[false_block->name()]);
      } else if (dynmatch(JumpInst, jump, inst)) {
        lwir::Span<Reg> copies = _builder.alloc_regs(jump->block()->args().size());
        for (Arg* arg : jump->block()->args()) {
          copies[arg->index()] = vreg(arg->type());
          move(copies[arg->index()], vreg(jump->arg(arg->index())));
        }
        for (Arg* arg : jump->block()->args()) {
          move(vreg(arg), copies[arg->index()]);
        }
        _builder.jmp(_blocks[jump->block()->name()]);
      } else if (dynmatch(ExitInst, exit, inst)) {
        CallInst* call = dynamic_cast<CallInst*>(exit->prev());
        if (!call || !call->flags().has(CallFlags::MustTail)) {
          _builder.ret();
        }
      } else {
        inst->write(std::cerr);
        std::cerr << std::endl;
        throw_error(std::runtime_error, "Unsupported instruction");
      }
    }

    void isel() {
      for (Block* block : _section->rev_range()) {
        X86Block* x86block = _blocks[block->name()];
        
        // Keep track of backedges, to identify loops
        if (dynmatch(JumpInst, jump, block->terminator())) {
          _blocks[jump->block()->name()]->add_incoming(x86block);
        } else if (dynmatch(BranchInst, branch, block->terminator())) {
          _blocks[branch->true_block()->name()]->add_incoming(x86block);
          _blocks[branch->false_block()->name()]->add_incoming(x86block);
        }

        // isel
        _builder.set_block(x86block);
        for (Inst* inst : block->rev_range()) {
          if (inst->has_side_effect() ||
              inst->is_terminator() ||
              !_vregs.at(inst).is_invalid()) {
            
            _builder.move_before(_builder.block(), _builder.block()->first());
            
            #ifdef METAJIT_DEBUG
            {
              std::ostringstream stream;
              if (inst->type() != Type::Void) {
                inst->write_arg(stream);
                stream << " (" << _vregs.at(inst) << ")";
                stream << " = ";
              }
              inst->write(stream);
              _builder.comment(stream.str());
            }
            #endif

            isel(inst, block);
          }
        }

        // Add pseudo uses after loops
        if (x86block->loop()) {
          for (size_t it = x86block->name() + 1; it <= x86block->loop()->name(); it++) {
            X86Block* inner_end = _blocks[it]->loop();
            if (inner_end && inner_end->name() > x86block->loop()->name()) {
              x86block->set_loop(inner_end);
            }
          }

          // We added an extra block at the end, so this should always be the case
          assert(x86block->loop()->name() + 1 < _blocks.size());
          X86Block* after_end = _blocks[x86block->loop()->name() + 1];

          // The only instructions that can be live across loops are those
          // which are defined before the loop (name < (*loop->begin())->name())
          // and used inside the loop (vreg exists)

          size_t max_name = (*block->begin())->name();
          assert(max_name < _section->name_count());
          _builder.move_to_begin(after_end);
          for (size_t it = 0; it < max_name; it++) {
            Reg vreg = _vregs.at_name(it);
            if (vreg.is_virtual()) {
              _builder.pseudo_use(vreg);
            }
          }
        }
      }
    }

    void autoname_insts() {
      size_t inst_name = 0;
      for (X86Block* block : _blocks) {
        for (X86Inst* inst : *block) {
          inst->set_name(inst_name++);
        }
      }
    }

    class StackOffsetAlloc {
    private:
      size_t _max_offset = 0;
      std::vector<size_t> _returned_offsets;
      size_t _alignment = 8;

      static size_t align_up(size_t value, size_t alignment) {
        return (value + alignment - 1) & -alignment;
      }
    public:
      StackOffsetAlloc() {}

      void require_alignment(size_t alignment) {
        if (alignment == 0 || alignment > 16 || (alignment & (alignment - 1)) != 0) {
          throw_error(std::runtime_error, "Unsupported x86 stack alignment: " << alignment);
        }
        _alignment = std::max(_alignment, alignment);
      }

      size_t frame_size() const {
        return align_up(_max_offset + 8, _alignment) - 8;
      }

      size_t alloc() {
        if (_returned_offsets.empty()) {
          size_t offset = align_up(_max_offset, 8);
          _max_offset = offset + 8;
          return offset;
        } else {
          size_t offset = _returned_offsets.back();
          _returned_offsets.pop_back();
          return offset;
        }
      }

      size_t alloc_bytes(size_t size, size_t alignment = 8) {
        assert(size > 0);
        require_alignment(alignment);
        size_t offset = align_up(_max_offset, alignment);
        _max_offset = offset + size;
        return offset;
      }

      void free(size_t offset) {
        _returned_offsets.push_back(offset);
      }
    };

    class RegFileState {
    private:
      std::vector<Reg> _regs;
      uint32_t _free = 0xffffffff;
      uint32_t _max_free = 0xffffffff;
      
      std::vector<size_t> _lru;
      size_t _lru_count = 0;
    public:
      RegFileState() {
        _regs.resize(32, Reg());
        _lru.resize(32, 0);

        disable(Reg::X86_RSP());
        disable(Reg::X86_RBP());

        _free = _max_free;
      }

      size_t size() const {
        return _regs.size();
      }

      void disable(Reg preg) {
        assert(preg.is_physical());
        _max_free &= ~(1u << preg.id());
        _lru[preg.id()] = ~size_t(0);
      }

      const Reg operator[](Reg reg) const {
        assert(reg.is_physical());
        return _regs[reg.id()];
      }

      void set(Reg preg, Reg vreg) {
        assert(preg.is_physical() && vreg.is_virtual());
        _regs[preg.id()] = vreg;
        _free &= ~(1u << preg.id());
      }

      void touch(Reg preg) {
        assert(preg.is_physical());
        if (is_disabled(preg)) {
          return;
        }
        _lru[preg.id()] = _lru_count++;
      }

      void free(Reg preg) {
        assert(preg.is_physical());
        _regs[preg.id()] = Reg();
        _free |= (1u << preg.id()) & _max_free;
      }

      bool is_free(Reg preg) const {
        assert(preg.is_physical());
        return (_free & (1u << preg.id())) != 0;
      }

      bool is_disabled(Reg preg) const {
        assert(preg.is_physical());
        return (_max_free & (1u << preg.id())) == 0;
      }

      Reg get_free_reg(RegClass reg_class) {
        uint32_t free = _free & reg_class.mask();
        if (free == 0) {
          return Reg();
        } else {
          return Reg::phys(__builtin_ctz(free));
        }
      }

      Reg get_lru(RegClass reg_class) {
        size_t min_index = 0;
        size_t min_value = ~size_t(0);
        for (uint32_t mask = reg_class.mask(); mask != 0; mask &= mask - 1) {
          size_t it = __builtin_ctz(mask);
          if (_lru[it] < min_value) {
            min_value = _lru[it];
            min_index = it;
          }
        }
        assert(min_value != ~size_t(0));
        return Reg::phys(min_index);
      }

      #ifndef NDEBUG
      void assert_invariant() const {
        for (size_t it = 0; it < _regs.size(); it++) {
          if (!is_disabled(Reg::phys(it))) {
            assert(_regs[it].is_invalid() == is_free(Reg::phys(it)));
          }
        }
      }
      #else
      __attribute__((always_inline))
      void assert_invariant() const {}
      #endif

      void load_state(Reg* state) {
        _free = _max_free;
        for (size_t it = 0; it < _regs.size(); it++) {
          _regs[it] = state[it];
          if (!_regs[it].is_invalid()) {
            _free &= ~(1u << it);
          }
        }
        assert_invariant();
      }

      void merge_state(Reg* state) {
        assert_invariant();
        for (size_t it = 0; it < _regs.size(); it++) {
          if (state[it] != _regs[it]) {
            state[it] = Reg();
          }
        }
      }

      void write_state(std::ostream& stream, const Reg* regs) const {
        stream << "[";
        for (size_t it = 0; it < _regs.size(); it++) {
          if (it != 0) {
            stream << ", ";
          }
          stream << Reg::phys(it) << "=";
          if (regs[it].is_invalid()) {
            stream << "<free>";
          } else if (is_disabled(Reg::phys(it))) {
            stream << "<disabled>";
          } else {
            stream << regs[it];
          }
        }
        stream << "]";
      }

      void write(std::ostream& stream) const {
        assert_invariant();
        write_state(stream, _regs.data());
      }
    };

    StackOffsetAlloc _stack_offset_alloc;

    void spill(RegFileState& reg_file, Reg preg, bool allow_spill_to_reg = true) {
      Reg vreg = reg_file[preg];
      if (vreg.is_virtual()) {
        VRegInfo& info = _vreg_info[vreg.id()];
        Reg free_reg = reg_file.get_free_reg(info.reg_class);
        if (allow_spill_to_reg && free_reg.is_physical()) {
          // No need to spill, just move to free reg
          move(free_reg, preg);
          reg_file.free(preg);
          info.current_reg = free_reg;
          reg_file.set(free_reg, vreg);
        } else {
          if (info.stack_offset == ~size_t(0)) {
            info.stack_offset = _stack_offset_alloc.alloc();
          }
          X86Inst::Mem mem(Reg::X86_RSP(), (int32_t) info.stack_offset);
          if (info.reg_class == RegClass::X86_FLOAT()) {
            _builder.movsd_mem(mem, preg);
          } else {
            _builder.mov64_mem(mem, preg);
          }
          reg_file.free(preg);
          info.current_reg = Reg();
        }
      }
    }

    void unspill(RegFileState& reg_file, Reg vreg, Reg preg) {
      assert(vreg.is_virtual());
      VRegInfo& info = _vreg_info[vreg.id()];
      if (info.current_reg.is_physical()) {
        // No need to unspill, just move from current reg
        move(preg, info.current_reg);
        reg_file.free(info.current_reg);
      } else {
        assert(info.stack_offset != ~size_t(0));
        X86Inst::Mem mem(Reg::X86_RSP(), (int32_t) info.stack_offset);
        if (info.reg_class == RegClass::X86_FLOAT()) {
          _builder.movsd(preg, mem);
        } else {
          _builder.mov64(preg, mem);
        }
      }
      info.current_reg = preg;
      reg_file.set(preg, vreg);
    }

    void spill_and_unspill(RegFileState& reg_file,
                           Reg preg,
                           Reg vreg,
                           bool is_def,
                           bool allow_spill_to_reg = true) {
      assert(preg.is_physical());
      spill(reg_file, preg, allow_spill_to_reg);
      if (vreg.is_virtual()) {
        VRegInfo& info = _vreg_info[vreg.id()];
        if (is_def) {
          info.current_reg = preg;
          reg_file.set(preg, vreg);
        } else {
          unspill(reg_file, vreg, preg);
        }
        reg_file.touch(preg); 
      }
    }

    static bool is_reg_mov(X86Inst* inst) {
      return (inst->kind() == X86Inst::Kind::Mov64 ||
              inst->kind() == X86Inst::Kind::MovSS ||
              inst->kind() == X86Inst::Kind::MovSD) &&
             std::holds_alternative<Reg>(inst->rm());
    }

    bool is_foldable_mov(X86Inst* inst) {
      if (is_reg_mov(inst)) {
        Reg src = std::get<Reg>(inst->rm());
        Reg dst = inst->reg();
        assert(src.is_virtual() && dst.is_virtual());
        if (_vreg_info[src.id()].current_reg.is_physical() &&
            _vreg_info[src.id()].interval.max == inst->name() &&
            _vreg_info[dst.id()].interval.min == inst->name() &&
            _vreg_info[dst.id()].fixed.is_invalid()) {
          return true;
        }
      } 
      return false;
    }

    void load_state(RegFileState& reg_file, Reg* state) {
      for (size_t it = 0; it < reg_file.size(); it++) {
        Reg preg = Reg::phys(it);
        if (reg_file[preg].is_virtual()) {
          _vreg_info[reg_file[preg].id()].current_reg = Reg();
        }
      }
      reg_file.load_state(state);
      for (size_t it = 0; it < reg_file.size(); it++) {
        Reg preg = Reg::phys(it);
        if (reg_file[preg].is_virtual()) {
          _vreg_info[reg_file[preg].id()].current_reg = preg;
        }
      }
    }

    void spill_all(RegFileState& reg_file) {
      for (size_t it = 0; it < reg_file.size(); it++) {
        if (!reg_file.is_free(Reg::phys(it))) {
          spill(reg_file, Reg::phys(it), false);
        }
      }
    }

    bool is_def_only(Reg reg, X86Inst* inst) {
      VRegInfo& info = _vreg_info[reg.id()];

      // Special case for mov instructions.
      // Since they are used for block arguments, the register may
      // be def-only even if the instruction is not the first in
      // the register's live interval.
      if (is_reg_mov(inst)) {
        Reg src = std::get<Reg>(inst->rm());
        Reg dst = inst->reg();
        if (reg != src && reg == dst) {
          return true;
        }
      }

      return inst->name() == info.interval.min; 
    }

    void regalloc() {
      for (X86Block* block : _blocks) {
        for (X86Inst* inst : *block) {
          inst->visit_regs([&](Reg reg) {
            assert(reg.is_virtual());
            _vreg_info[reg.id()].interval.incl(inst->name());
          });

          if (inst->kind() == X86Inst::Kind::Call || inst->kind() == X86Inst::Kind::TailJump) {
            X86CallData* data = (X86CallData*) inst->data();
            for (Reg arg : data->args) {
              assert(arg.is_virtual());
              _vreg_info[arg.id()].interval.incl(inst->name());
            }
            if (data->ret.is_virtual()) {
              _vreg_info[data->ret.id()].interval.incl(inst->name());
            }
          } else if (inst->kind() == X86Inst::Kind::ReentryPoint) {
            X86ReentryPointData* data = (X86ReentryPointData*) inst->data();
            for (Reg arg : data->args) {
              assert(arg.is_virtual());
              _vreg_info[arg.id()].interval.incl(inst->name());
            }
          }
        }
      }

      RegFileState reg_file;

      Reg* initial_state = (Reg*) _allocator.alloc(sizeof(Reg) * reg_file.size(), alignof(Reg));
      std::fill(initial_state, initial_state + reg_file.size(), Reg());

      for (Arg* arg : _section->entry()->args()) {
        Reg input = _input_vregs.at(arg->index());
        VRegInfo& info = _vreg_info[input.id()];
        info.interval.incl(0);
        assert(info.fixed.is_physical() && "Entry arguments must be in fixed registers");
        initial_state[info.fixed.id()] = input;
      }
      _blocks[0]->set_regalloc(initial_state);

      for (size_t block_index = 0; block_index < _blocks.size(); block_index++) {
        X86Block* block = _blocks[block_index];
        if (block->regalloc()) {
          load_state(reg_file, block->regalloc());
        }

        for (auto it = block->begin(); it != block->end(); ) {
          X86Inst* inst = *it;
          _builder.move_before(block, inst);

          if (inst->kind() == X86Inst::Kind::PseudoUse ||
              inst->kind() == X86Inst::Kind::PseudoDef) {
            it = it.erase(); // Not needed after regalloc
          } else if (is_foldable_mov(inst)) {
            Reg src = std::get<Reg>(inst->rm());
            Reg dst = inst->reg();

            if (src == dst) {
              it = it.erase();
              continue;
            }

            VRegInfo& src_info = _vreg_info[src.id()];
            VRegInfo& dst_info = _vreg_info[dst.id()];

            dst_info.current_reg = src_info.current_reg;
            reg_file.set(src_info.current_reg, dst);
            reg_file.touch(src_info.current_reg);
            src_info.current_reg = Reg();

            it = it.erase();
            continue;
          } else if (inst->kind() == X86Inst::Kind::ReentryPoint) {
            X86ReentryPointData* data = (X86ReentryPointData*) inst->data();
            spill_all(reg_file);
            ReentryPointRecord& record = _reentry_points[data->index];
            for (Reg arg : data->args) {
              VRegInfo& info = _vreg_info[arg.id()];
              assert(info.stack_offset != ~size_t(0));
              record.arg_offsets.push_back(info.stack_offset);
            }
            it++;
            continue;
          } else if (inst->kind() == X86Inst::Kind::Call || inst->kind() == X86Inst::Kind::TailJump) {
            X86CallData* data = (X86CallData*) inst->data();
            CallConvInfo info(data->call_conv);

            for (size_t it = 0; it < reg_file.size(); it++) {
              Reg preg = Reg::phys(it);
              if (!reg_file.is_free(preg) &&
                  !info.is_preserved(preg) &&
                  std::find(data->args.begin(), data->args.end(), reg_file[preg]) == data->args.end() &&
                  reg_file[preg] != std::get<Reg>(inst->rm())) {
                spill(reg_file, preg, false);
              }
            }

            inst->visit_regs([&](Reg& reg) {
              VRegInfo& info = _vreg_info[reg.id()];
              assert(info.current_reg.is_physical());
              reg_file.touch(info.current_reg);
              reg = info.current_reg;
            });

            for (size_t it = 0; it < reg_file.size(); it++) {
              Reg preg = Reg::phys(it);
              Reg vreg = reg_file[preg];
              if (vreg.is_virtual() && !info.is_preserved(preg)) {
                reg_file.free(preg);
                _vreg_info[vreg.id()].current_reg = Reg();
              }
            }

            VRegInfo& ret_info = _vreg_info[data->ret.id()];
            if (ret_info.interval.max > inst->name()) {
              ret_info.current_reg = ret_info.fixed;
              reg_file.set(ret_info.fixed, data->ret);
              reg_file.touch(ret_info.fixed);
            }

            it++;
            continue;
          } else {
            inst->visit_regs([&](Reg reg) {
              VRegInfo& info = _vreg_info[reg.id()];
              if (info.current_reg.is_invalid() && info.fixed.is_physical()) {
                spill_and_unspill(
                  reg_file,
                  info.fixed,
                  reg,
                  is_def_only(reg, inst),
                  inst->kind() != X86Inst::Kind::PseudoDef
                );
              } else if (info.current_reg.is_physical()) {
                reg_file.touch(info.current_reg);
              }
            });

            inst->visit_regs([&](Reg reg) {
              VRegInfo& info = _vreg_info[reg.id()];
              if (info.current_reg.is_invalid() && !info.fixed.is_physical()) {
                Reg preg = reg_file.get_free_reg(info.reg_class);
                if (!preg.is_physical()) {
                  preg = reg_file.get_lru(info.reg_class);
                }
                spill_and_unspill(reg_file, preg, reg, is_def_only(reg, inst));
              }
            });

            inst->visit_regs([&](Reg& reg) {
              VRegInfo& info = _vreg_info[reg.id()];
              assert(info.current_reg.is_physical());
              reg_file.touch(info.current_reg);
              reg = info.current_reg;
            });

            it++;
          }

          inst->visit_regs([&](Reg& reg) {
            VRegInfo* info;
            if (reg.is_virtual()) {
              info = &_vreg_info[reg.id()];
              if (info->current_reg.is_invalid()) {
                return; // Already deallocated
              }
            } else {
              if (reg_file[reg].is_invalid()) {
                return; // Already deallocated
              }
              info = &_vreg_info[reg_file[reg].id()];
            }
            if (inst->name() == info->interval.max) {
              reg_file.free(info->current_reg);
              info->current_reg = Reg();
              if (info->stack_offset != ~size_t(0)) {
                _stack_offset_alloc.free(info->stack_offset);
              }
            }
          });

          if (std::holds_alternative<X86Block*>(inst->imm())) {
            X86Block* target = std::get<X86Block*>(inst->imm());
            if (target->regalloc()) {
              if (inst->kind() != X86Inst::Kind::Jmp) {
                X86Block* edge = _builder.build_block();
                edge->set_name(block->name());
                Reg* state = (Reg*) _allocator.alloc(sizeof(Reg) * reg_file.size(), alignof(Reg));
                for (size_t it = 0; it < reg_file.size(); it++) {
                  state[it] = reg_file[Reg::phys(it)];
                }
                edge->set_regalloc(state);
                _builder.move_before(edge, nullptr);
                _builder.jmp(target)->set_name(inst->name());
                _blocks.insert(_blocks.begin() + block_index + 1, edge);
                inst->set_imm(edge);
                continue;
              }
              // Restore regalloc state
              if (target->name() < block->name()) {
                // Backedge
                assert(target->loop());
              }
              #ifdef METAJIT_DEBUG
              {
                std::ostringstream stream;
                stream << "Restoring register state for block " << target->name() << " from ";
                reg_file.write(stream);
                _builder.comment(stream.str());
              }
              #endif
              for (size_t it = 0; it < reg_file.size(); it++) {
                Reg preg = Reg::phys(it);
                Reg current_vreg = reg_file[preg];
                Reg target_vreg = target->regalloc()[it];
                if (current_vreg != target_vreg) {
                  spill_and_unspill(reg_file, preg, target_vreg, /*is_def=*/ false, /*allow_spill_to_reg=*/ false);
                }
              }
              #ifdef METAJIT_DEBUG
              {
                std::ostringstream stream;
                stream << "After restoring register state for block " << target->name() << ": ";
                reg_file.write(stream);
                _builder.comment(stream.str());
              }
              {
                std::ostringstream stream;
                stream << "Expected register state: ";
                reg_file.write_state(stream, target->regalloc());
                _builder.comment(stream.str());
              }
              #endif
              #ifndef NDEBUG
              for (size_t it = 0; it < reg_file.size(); it++) {
                // Register file state must refine the target block's regalloc state
                assert(target->regalloc()[it].is_invalid() || reg_file[Reg::phys(it)] == target->regalloc()[it]);
              }
              #endif
            } else {
              Reg* state = (Reg*) _allocator.alloc(sizeof(Reg) * reg_file.size(), alignof(Reg));
              for (size_t it = 0; it < reg_file.size(); it++) {
                Reg reg = reg_file[Reg::phys(it)];
                if (reg.is_virtual() && _vreg_info[reg.id()].interval.max >= target->first()->name()) {
                  state[it] = reg;
                } else {
                  state[it] = Reg();
                }
              }
              target->set_regalloc(state);
            }
          }
        }
      }

      for (size_t it = 0; it < _blocks.size(); it++) {
        _blocks[it]->set_name(it);
      }

      #ifdef METAJIT_DEBUG
      for (X86Block* block : _blocks) {
        if (block->regalloc()) {
          _builder.move_to_begin(block);
          std::ostringstream stream;
          stream << "Register File: ";
          reg_file.write_state(stream, block->regalloc());
          _builder.comment(stream.str());
        }
      }
      #endif
    }

    void graph_coloring_regalloc() {
      // Not performance critical, since it is not used for JIT, so we can afford to be a bit naive here

      std::vector<std::set<X86Block*>> incoming(_blocks.size());
      std::map<Reg, std::set<Reg>> merge;

      for (X86Block* block : _blocks) {
        for (X86Inst* inst : *block) {
          if (std::holds_alternative<X86Block*>(inst->imm())) {
            X86Block* target = std::get<X86Block*>(inst->imm());
            incoming[target->name()].insert(block);
          }

          if (is_reg_mov(inst)) {
            Reg src = std::get<Reg>(inst->rm());
            Reg dst = inst->reg();
            if (src.is_virtual() && dst.is_virtual()) {
              merge[src].insert(dst);
              merge[dst].insert(src);
            }
          }
        }
      }

      std::vector<std::set<Reg>> liveness_at_exit(_blocks.size());
      std::vector<std::set<Reg>> conflicts(_vreg_info.size());

      bool changed = true;
      while (changed) {
        changed = false;

        for (X86Block* block : _blocks) {
          std::set<Reg> live = liveness_at_exit.at(block->name());
          for (X86Inst* inst : block->rev_range()) {
            inst->visit_defs([&](Reg reg) {
              live.erase(reg);
            });
            inst->visit_uses([&](Reg reg) {
              live.insert(reg);
            });

            for (Reg reg : live) {
              for (Reg other : live) {
                if (reg != other && _vreg_info[reg.id()].reg_class == _vreg_info[other.id()].reg_class) {
                  conflicts.at(reg.id()).insert(other);
                }
              }
            }
          }

          for (X86Block* pred : incoming.at(block->name())) {
            std::set<Reg>& pred_live = liveness_at_exit.at(pred->name());
            for (Reg reg : live) {
              if (pred_live.find(reg) == pred_live.end()) {
                pred_live.insert(reg);
                changed = true;
              }
            }
          }
        }
      }

      #ifdef METAJIT_REGALLOC_DOT
      {
        std::ofstream stream("regalloc.dot");
        stream << "graph {" << std::endl;
        for (size_t it = 0; it < _vreg_info.size(); it++) {
          stream << "  v" << it << ";" << std::endl;
        }
        for (size_t it = 0; it < conflicts.size(); it++) {
          for (Reg conflict : conflicts.at(it)) {
            if (it < conflict.id()) {
              stream << "  v" << it << " -- v" << conflict.id() << ";" << std::endl;
            }
          }
        }
        stream << "}" << std::endl;
      }
      #endif

    
      std::vector<Reg> order;
      std::vector<bool> closed(_vreg_info.size(), false);
      std::vector<std::variant<Reg, size_t>> assigned(_vreg_info.size(), Reg());

      std::vector<size_t> degrees(_vreg_info.size(), 0);
      std::set<std::pair<size_t, Reg>> queue;
      for (size_t it = 0; it < _vreg_info.size(); it++) {
        if (_vreg_info.at(it).fixed.is_physical()) {
          assigned.at(it) = _vreg_info.at(it).fixed;
          closed.at(it) = true;
        } else {
          degrees[it] = conflicts.at(it).size();
          queue.insert({degrees[it], Reg::virt(it)});
        }
      }

      while (!queue.empty()) {
        auto it = queue.begin();
        Reg reg = it->second;
        assert(!closed.at(reg.id()));
        assert(degrees.at(reg.id()) == it->first);
        queue.erase(it);
        
        order.push_back(reg);
        closed.at(reg.id()) = true;
        for (Reg conflict : conflicts.at(reg.id())) {
          if (!closed.at(conflict.id())) {
            queue.erase({degrees[conflict.id()], conflict});
            degrees[conflict.id()]--;
            queue.insert({degrees[conflict.id()], conflict});
          }
        }
      }

      for (size_t it = order.size(); it-- > 0; ) {
        Reg reg = order.at(it);
        assert(reg.is_virtual());

        uint32_t free_mask = _vreg_info[reg.id()].reg_class.mask();
        free_mask &= ~(1u << Reg::X86_RSP().id());
        free_mask &= ~(1u << Reg::X86_RBP().id());
        for (Reg conflict : conflicts.at(reg.id())) {
          if (std::holds_alternative<Reg>(assigned.at(conflict.id()))) {
            Reg assigned_reg = std::get<Reg>(assigned.at(conflict.id()));
            if (assigned_reg.is_physical()) {
              free_mask &= ~(1u << assigned_reg.id());
            }
          }
        }

        if (free_mask == 0) {
          // Spill
          assigned.at(reg.id()) = _stack_offset_alloc.alloc();
        } else {
          bool merged = false;
          if (merge.find(reg) != merge.end()) {
            std::set<Reg> open = merge.at(reg);
            std::set<Reg> closure_conflicts = conflicts.at(reg.id());
            std::set<Reg> closed;

            while (!open.empty()) {
              Reg merge_reg = *open.begin();
              open.erase(open.begin());
              closed.insert(merge_reg);

              if (closure_conflicts.find(merge_reg) != closure_conflicts.end()) {
                continue; // Can't merge with this register
              }

              closure_conflicts.insert(conflicts.at(merge_reg.id()).begin(), conflicts.at(merge_reg.id()).end());

              if (std::holds_alternative<Reg>(assigned.at(merge_reg.id())) &&
                  std::get<Reg>(assigned.at(merge_reg.id())).is_physical()) {
                Reg assigned_merge_reg = std::get<Reg>(assigned.at(merge_reg.id()));
                if ((free_mask & (1u << assigned_merge_reg.id())) != 0) {
                  assigned.at(reg.id()) = assigned_merge_reg;
                  merged = true;
                  break;
                }
              } 
              
              uint32_t merge_free_mask = free_mask;
              for (Reg conflict : conflicts.at(merge_reg.id())) {
                if (std::holds_alternative<Reg>(assigned.at(conflict.id()))) {
                  Reg assigned_conflict = std::get<Reg>(assigned.at(conflict.id()));
                  if (assigned_conflict.is_physical()) {
                    merge_free_mask &= ~(1u << assigned_conflict.id());
                  }
                }
              }

              if (merge_free_mask == 0) {
                continue; // No free registers for this merge candidate
              }

              free_mask = merge_free_mask;
            }
          }

          if (!merged) {
            assigned.at(reg.id()) = Reg::phys(__builtin_ctz(free_mask));
          }
        }
      }

      for (X86Block* block : _blocks) {
        for (auto it = block->begin(); it != block->end(); ) {
          X86Inst* inst = *it;

          if (inst->kind() == X86Inst::Kind::PseudoUse ||
              inst->kind() == X86Inst::Kind::PseudoDef) {
            it = it.erase(); // Not needed after regalloc
          } else {
            inst->visit_regs([&](Reg& reg) {
              if (reg.is_virtual()) {
                std::variant<Reg, size_t> assign = assigned.at(reg.id());
                if (std::holds_alternative<Reg>(assign)) {
                  reg = std::get<Reg>(assign);
                } else {
                  assert(false); // TODO
                }
              }
            });

            if (is_reg_mov(inst)) {
              Reg src = std::get<Reg>(inst->rm());
              Reg dst = inst->reg();
              if (src == dst) {
                it = it.erase();
                continue;
              }
            }

            it++;
          }
        }
      }
    }

    static std::optional<X86Inst::Kind> invert_branch(X86Inst::Kind kind) {
      switch (kind) {
        case X86Inst::Kind::JE: return X86Inst::Kind::JNE;
        case X86Inst::Kind::JNE: return X86Inst::Kind::JE;
        case X86Inst::Kind::JL: return X86Inst::Kind::JGE;
        case X86Inst::Kind::JGE: return X86Inst::Kind::JL;
        case X86Inst::Kind::JB: return X86Inst::Kind::JAE;
        case X86Inst::Kind::JAE: return X86Inst::Kind::JB;
        default: return std::nullopt;
      }
    }

    void peephole() {
      for (X86Block* block : _blocks) {
        for (auto it = block->begin(); it != block->end(); ) {
          X86Inst* inst = *it;

          if (std::holds_alternative<X86Block*>(inst->imm())) {
            for (size_t steps = 0; steps < _blocks.size(); steps++) {
              X86Inst* jump = std::get<X86Block*>(inst->imm())->first();
              while (jump && jump->kind() == X86Inst::Kind::Comment) {
                jump = jump->next();
              }
              if (!jump || jump->next() || jump->kind() != X86Inst::Kind::Jmp ||
                  jump->imm() == inst->imm()) {
                break;
              }
              inst->set_imm(jump->imm());
            }
          }

          std::optional<X86Inst::Kind> inverted = invert_branch(inst->kind());
          if (inverted &&
              std::holds_alternative<X86Block*>(inst->imm()) &&
              block->name() + 1 < _blocks.size() &&
              std::get<X86Block*>(inst->imm()) == _blocks[block->name() + 1]) {
            X86Inst* next = inst->next();
            if (next && next->kind() == X86Inst::Kind::Jmp && !next->next()) {
              inst->set_kind(*inverted);
              inst->set_imm(next->imm());
              block->insts().remove(next);
              continue;
            }
          }

          if (((inst->kind() == X86Inst::Kind::Mov8Imm ||
                inst->kind() == X86Inst::Kind::Mov32Imm ||
                inst->kind() == X86Inst::Kind::Mov64Imm) &&
              std::holds_alternative<Reg>(inst->rm())) ||
              inst->kind() == X86Inst::Kind::Mov64Imm64) {
            if (std::holds_alternative<uint64_t>(inst->imm())) {
              uint64_t value = std::get<uint64_t>(inst->imm());
              if (value == 0) {
                // Replace with xor reg, reg
                inst->set_kind(X86Inst::Kind::Xor64);
                inst->set_imm(std::monostate());
                if (inst->kind() == X86Inst::Kind::Mov64Imm64) {
                  inst->set_rm(inst->reg());
                } else {
                  inst->set_reg(std::get<Reg>(inst->rm()));
                }
              }
            }
          } else if (inst->kind() == X86Inst::Kind::Jmp &&
                      inst->next() == nullptr &&
                      std::holds_alternative<X86Block*>(inst->imm()) &&
                      block->name() + 1 < _blocks.size()) {
            X86Block* target_block = std::get<X86Block*>(inst->imm());
            if (target_block == _blocks[block->name() + 1]) {
              it = it.erase();
              continue;
            }
          }

          ++it;
        }
      }
    }

    void insert_stack_frame() {
      size_t stack_frame_size = _stack_offset_alloc.frame_size();
      if (stack_frame_size == 0) {
        return;
      }

      _builder.move_to_begin(_blocks[0]);
      _builder.sub64_imm(Reg::X86_RSP(), (uint64_t) stack_frame_size);

      for (X86Block* block : _blocks) {
        for (X86Inst* inst : *block) {
          if (inst->kind() == X86Inst::Kind::Ret || inst->kind() == X86Inst::Kind::TailJump) {
            _builder.move_before(block, inst);
            _builder.add64_imm(Reg::X86_RSP(), (uint64_t) stack_frame_size);
          }
        }
      }
    }

    void run(const std::vector<Reg>& input_pregs) {
      #ifdef METAJIT_STATS
      _stats.total.start();
      #define with_timer(name, code) \
        _stats.name.start(); \
        code; \
        _stats.name.stop();
      #else
      #define with_timer(name, code) code
      #endif

      _memory_deps.init(_section);
      _use_counts.init(_section);
      _vregs.init(_section);
      _input_vregs = _builder.alloc_regs(_section->entry()->args().size());

      for (Arg* arg : _section->entry()->args()) {
        Reg preg = input_pregs[arg->index()];
        Reg input = fix_to_preg(vreg(reg_class(preg)), preg);
        _input_vregs[arg->index()] = input;
        _vregs[arg] = input;
        if (!(reg_class(arg->type()) == reg_class(preg))) {
          _vregs[arg] = vreg(arg->type());
        }
      }

      // We create one extra block for pseudo_use instructions after loops
      _blocks.resize(_section->block_count() + 1, nullptr);
      for (size_t it = 0; it < _section->block_count() + 1; it++) {
        X86Block* x86_block = _builder.build_block();
        x86_block->set_name(it);
        _blocks[it] = x86_block;
      }

      memory_deps();
      with_timer(isel, isel());
      if (_blocks[0]->loop()) {
        X86Block* prologue = _builder.build_block();
        _builder.move_to_begin(prologue);
        _builder.jmp(_blocks[0]);
        _blocks.insert(_blocks.begin(), prologue);
        for (size_t it = 0; it < _blocks.size(); it++) {
          _blocks[it]->set_name(it);
        }
      }
      _builder.move_to_begin(_blocks[0]);
      for (Arg* arg : _section->entry()->args()) {
        Reg input = _input_vregs.at(arg->index());
        if (!(input == vreg(arg))) {
          if (is_float(arg->type())) {
            _builder.movq(vreg(arg), input);
          } else {
            _builder.movq_to_gp(vreg(arg), input);
          }
        }
      }
      autoname_insts();

      if (_mode == Mode::JIT) {
        with_timer(regalloc, regalloc());
      } else {
        assert(_reentry_points.empty());
        with_timer(regalloc, graph_coloring_regalloc());
      }

      insert_stack_frame();
      with_timer(peephole, peephole());

      #ifdef METAJIT_STATS
      _stats.total.stop();
      #endif
      #undef with_timer
    }
  public:
    X86CodeGen(Section* section,
               const std::vector<Reg>& input_pregs,
               Mode mode = Mode::JIT,
               const SymbolMap& symbols = SymbolMap()):
        Pass(section),
        _section(section),
        _mode(mode),
        _symbols(symbols),
        _allocator(section->allocator()),
        _builder(section->allocator(), nullptr) {

      assert(_section->ordering() >= BlockOrdering::Natural);
      run(input_pregs);
    }

    X86CodeGen(Section* section,
               Allocator& allocator,
               const std::vector<Reg>& input_pregs,
               Mode mode = Mode::JIT,
               const SymbolMap& symbols = SymbolMap()):
        Pass(section),
        _section(section),
        _allocator(allocator),
        _mode(mode),
        _symbols(symbols),
        _builder(allocator, nullptr) {

      assert(_section->ordering() >= BlockOrdering::Natural);
      run(input_pregs);
    }

    struct Label {
      size_t pos = 0;
      size_t size = 0;
      size_t ref = 0;
      X86Block* to = nullptr;

      Label() {}
    };

    void emit(std::vector<uint8_t>& buffer) {
      std::vector<Label> labels;
      std::vector<size_t> offsets(_blocks.size(), 0);
      for (X86Block* block : _blocks) {
        offsets[block->name()] = buffer.size();
        for (X86Inst* inst : *block) {
          if (inst->kind() == X86Inst::Kind::ReentryPoint) {
            _reentry_points[((X86ReentryPointData*) inst->data())->index].code_offset = buffer.size();
          }
          emit(inst, buffer, labels);
        }
      }

      for (const Label& label : labels) {
        int64_t value = offsets[label.to->name()] - label.ref;
        for (size_t it = 0; it < label.size; it++) {
          buffer[label.pos + it] = (value >> (it * 8)) & 0xff;
        }
      }
    }

    void emit(X86Inst* inst, std::vector<uint8_t>& buffer, std::vector<Label>& labels) {
      Reg reg = inst->reg();
      X86Inst::RM rm = inst->rm();
      std::optional<uint64_t> imm;
      if (std::holds_alternative<uint64_t>(inst->imm())) {
        imm = std::get<uint64_t>(inst->imm());
      } else if (std::holds_alternative<X86Block*>(inst->imm())) {
        imm = 0; // Inserted later
      }

      auto byte = [&](uint8_t value) {
        buffer.push_back(value);
      };

      auto reg_extensions = [&]() {
        uint8_t bits = ((reg.id() >> 3) & 1) << 2; // R
        if (std::holds_alternative<Reg>(rm)) {
          bits |= (std::get<Reg>(rm).id() >> 3) & 1; // B
        } else if (std::holds_alternative<X86Inst::Mem>(rm)) {
          X86Inst::Mem mem = std::get<X86Inst::Mem>(rm);
          bits |= (mem.base.id() >> 3) & 1; // B
          if (!mem.index.is_invalid()) {
            bits |= ((mem.index.id() >> 3) & 1) << 1; // X
          }
        }
        return bits;
      };

      auto vex = [&](bool w, uint8_t prefix) {
        byte(0xc4);
        byte(((~reg_extensions() & 7) << 5) | 2);
        byte((uint8_t(w) << 7) | ((~inst->vvvv().id() & 15) << 3) | prefix);
      };

      auto rex = [&](bool w = false) {
        uint8_t rex = 0x40 | reg_extensions();
        if (w) {
          rex |= 0x08;
        }
        byte(rex);
      };

      auto rex_w = [&]() {
        rex(true);
      };

      auto rex_opt = [&]() {
        bool need_rex = false;
        if ((reg.id() & 15) >= 8) {
          need_rex = true;
        } else if (std::holds_alternative<Reg>(rm)) {
          if ((std::get<Reg>(rm).id() & 15) >= 8) {
            need_rex = true;
          }
        } else if (std::holds_alternative<X86Inst::Mem>(rm)) {
          X86Inst::Mem mem = std::get<X86Inst::Mem>(rm);
          if (mem.base.id() >= 8) {
            need_rex = true;
          }
          if (!mem.index.is_invalid() && mem.index.id() >= 8) {
            need_rex = true;
          }
        }

        if (need_rex) {
          rex();
        }
      };

      auto modrm = [&]() {
        // Encode ModRM byte
        uint8_t modrm = 0;
        modrm |= (reg.id() & 0b111) << 3; // reg
        if (std::holds_alternative<Reg>(rm)) {
          modrm |= 0b11 << 6; // mod
          modrm |= std::get<Reg>(rm).id() & 0b111; // r/m
          byte(modrm);
        } else if (std::holds_alternative<X86Inst::Mem>(rm)) {
          X86Inst::Mem mem = std::get<X86Inst::Mem>(rm);

          if (mem.disp == 0 && (mem.base.id() & 0b111) != 0b101) {
            modrm |= 0b00 << 6;
          } else if (mem.disp >= -128 && mem.disp <= 127) {
            modrm |= 0b01 << 6;
          } else {
            modrm |= 0b10 << 6;
          }

          if (mem.scale == 0 && (mem.base.id() & 0b111) != 0b100) {
            modrm |= mem.base.id() & 0b111;
            byte(modrm);
          } else {
            modrm |= 0b100; // SIB
            byte(modrm);

            uint8_t scale = 0;
            uint8_t index = 0b100; // none
            uint8_t base = mem.base.id() & 0b111; // none

            switch (mem.scale) {
              case 0: break;
              case 1: scale = 0b00; break;
              case 2: scale = 0b01; break;
              case 4: scale = 0b10; break;
              case 8: scale = 0b11; break;
              default: assert(false && "Invalid scale");
            }

            if (mem.scale != 0 && !mem.index.is_invalid()) {
              index = mem.index.id() & 0b111;
            }

            uint8_t sib = scale << 6 | index << 3 | base;
            byte(sib);
          }

          if (mem.disp != 0 || (mem.base.id() & 0b111) == 0b101) {
            if (mem.disp >= -128 && mem.disp <= 127) {
              byte(mem.disp & 0xff);
            } else {
              byte(mem.disp & 0xff);
              byte((mem.disp >> 8) & 0xff);
              byte((mem.disp >> 16) & 0xff);
              byte((mem.disp >> 24) & 0xff);
            }
          }
        } else {
          inst->write(std::cerr);
          std::cerr << std::endl;

          assert(false && "Incomplete ModRM");
        }
      };

      auto imm_n = [&](size_t size) {
        if (std::holds_alternative<X86Block*>(inst->imm())) {
          Label label;
          label.pos = buffer.size();
          label.size = size;
          label.ref = buffer.size() + size;
          label.to = std::get<X86Block*>(inst->imm());
          labels.push_back(label);
        }
        assert(imm.has_value());
        for (size_t it = 0; it < size; it++) {
          byte((imm.value() >> (it * 8)) & 0xff);
        }
      };

      auto cond_begin = [&]() {
        Reg saved_reg = reg;
        X86Inst::RM saved_rm = rm;
        reg = Reg::phys(0);
        rm = inst->vvvv();
        rex();
        byte(0xf6);
        modrm();
        byte(1);
        reg = saved_reg;
        rm = saved_rm;
        byte(0x74);
        byte(0);
        return buffer.size();
      };

      auto cond_end = [&](size_t skip) {
        buffer[skip - 1] = buffer.size() - skip;
      };

      switch (inst->kind()) {
        #define x86_inst(name, lowercase, usedef, is_64_bit, opcode, ...) \
          case X86Inst::Kind::name: opcode; break;
        #include "x86insts.inc.hpp"

        default: assert(false && "Unknown x86 instruction");
      }
    }

    void save(const std::string& filename) {
      std::vector<uint8_t> buffer;
      emit(buffer);

      std::ofstream file(filename, std::ios::binary);
      if (!file) {
        assert(false && "Failed to open file for writing");
      }
      file.write((const char*) buffer.data(), buffer.size());
    }

    void write(std::ostream& stream) {
      for (X86Block* block : _blocks) {
        block->write(stream);
      }
    }

    void* deploy(CodeHeap& heap) {
      std::vector<uint8_t> bytes;
      emit(bytes);
      return heap.alloc(bytes.data(), bytes.size());
    }

    const std::vector<ReentryPointRecord>& reentry_points() const { return _reentry_points; }

    size_t frame_size() const { return _stack_offset_alloc.frame_size(); }

    size_t inst_count() const {
      size_t count = 0;
      for (X86Block* block : _blocks) {
        for (X86Inst* inst : *block) {
          count++;
        }
      }
      return count;
    }

    #ifdef METAJIT_STATS
    Stats stats() const { return _stats; }
    #else
    Stats stats() const { return Stats(); }
    #endif
  };
}
