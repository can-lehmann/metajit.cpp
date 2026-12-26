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

#include <iostream>
#include <sstream>
#include <vector>
#include <cassert>
#include <cinttypes>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <map>
#include <queue>
#include <optional>
#include <cstring>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <charconv>
#include <stdexcept>

#include "../lwir.cpp/lwir_utils.hpp"

#define dynmatch(Type, name, value) Type* name = dynamic_cast<Type*>(value)

#ifdef __cpp_exceptions
#define throw_error(Error, message, ...) { \
  std::ostringstream message_stream; \
  message_stream << message; \
  throw Error(message_stream.str(), ##__VA_ARGS__); \
}
#else
#define throw_error(Error, message, ...) { \
  std::cerr << message << std::endl; \
  std::abort(); \
}
#endif

using float32_t = float;
using float64_t = double;

namespace metajit {
  // WARNING: Does not deallocate, only use for testing
  class MallocAllocator {
  public:
    MallocAllocator() {}
    ~MallocAllocator() {}

    void* alloc(size_t size, size_t align) {
      return malloc(size);
    }
  };

  using Allocator = lwir::ArenaAllocator;

  class Timer {
  private:
    using Clock = std::chrono::high_resolution_clock;
    
    Clock::time_point _start;
    Clock::duration _time = Clock::duration::zero();
    bool _is_running = false;
  public:
    Timer() {}  

    void start() {
      assert(!_is_running && "Timer already running");
      _start = Clock::now();
      _is_running = true;
    }

    void stop() {
      Clock::time_point end = Clock::now();
      _time = end - _start;
      assert(_is_running && "Timer not running");
      _is_running = false;
    }

    bool is_running() const { return _is_running; }
    Clock::duration time() const { return _time; }

    size_t as_us() const { return std::chrono::duration_cast<std::chrono::microseconds>(_time).count(); }
  };

  inline std::string escape_json(const std::string& string) {
    // TODO: Check that this actually covers all cases
    // Right now it is not that important, since we do not handle untrusted input
    std::ostringstream stream;
    for (char chr : string) {
      switch (chr) {
        case '\"': stream << "\\\""; break;
        case '\\': stream << "\\\\"; break;
        case '/': stream << "\\/"; break;
        case '\n': stream << "\\n"; break;
        case '\t': stream << "\\t"; break;
        case '\r': stream << "\\r"; break;
        default: stream << chr; break;
      }
    }
    return stream.str();
  }

  enum class Highlight {
    None,
    Keyword,
    Comment,
    Constant,
    Type,
    Value,
    ArgName
  };

  class PrettyStream {
  private:
  public:
    virtual ~PrettyStream() {}

    operator std::ostream&() { return ostream(); }

    virtual std::ostream& ostream() = 0;
    virtual PrettyStream& operator<<(Highlight highlight) = 0;
  };

  class PlainPrettyStream: public PrettyStream {
  private:
    std::ostream& _stream;
  public:
    PlainPrettyStream(std::ostream& stream): _stream(stream) {}

    std::ostream& ostream() override { return _stream; }
    PrettyStream& operator<<(Highlight highlight) override {
      return *this;
    }
  };

  enum class Type {
    Void,
    Bool,
    Int8, Int16, Int32, Int64,
    Float32, Float64,
    Ptr
  };

  inline bool is_int(Type type) {
    return type == Type::Int8 ||
           type == Type::Int16 ||
           type == Type::Int32 ||
           type == Type::Int64;
  }

  inline bool is_float(Type type) {
    return type == Type::Float32 ||
           type == Type::Float64;
  }

  inline bool is_int_or_bool(Type type) {
    return is_int(type) || type == Type::Bool;
  }

  inline size_t type_size(Type type) {
    switch (type) {
      case Type::Void: return 0;
      case Type::Bool: return 1;
      case Type::Int8: return 1;
      case Type::Int16: return 2;
      case Type::Int32: return 4;
      case Type::Int64: return 8;
      case Type::Float32: return 4;
      case Type::Float64: return 8;
      case Type::Ptr: return sizeof(void*);
    }
    assert(false && "Unknown type");
    return 0;
  }

  inline size_t type_width(Type type) {
    if (type == Type::Bool) {
      return 1;
    } else {
      return type_size(type) * 8;
    }
  }

  inline uint64_t type_mask(Type type) {
    switch (type) {
      case Type::Void: return 0;
      case Type::Bool: return 1;
      default:
        if (type_size(type) >= 8) {
          return ~uint64_t(0);
        } else {
          return (uint64_t(1) << (type_size(type) * 8)) - 1;
        }
    }
  }

  inline uint64_t clz(Type type, uint64_t value) {
    value &= type_mask(type);
    return value ? __builtin_clzll(value) - (64 - type_width(type)) : type_width(type);
  }

  inline uint64_t rotate_left(Type type, uint64_t value, uint64_t count) {
    uint64_t mask = type_width(type) - 1;
    value &= type_mask(type);
    return ((value << (count & mask)) | (value >> (-count & mask))) & type_mask(type);
  }

  inline uint64_t shr_s(Type type, uint64_t value, uint64_t count) {
    uint64_t shift = 64 - type_width(type);
    return uint64_t(int64_t(value << shift) >> std::min<uint64_t>(shift + count, 63)) & type_mask(type);
  }

  inline uint64_t div_s(Type type, uint64_t a, uint64_t b) {
    uint64_t shift = 64 - type_width(type);
    return uint64_t((int64_t(a << shift) >> shift) / (int64_t(b << shift) >> shift)) & type_mask(type);
  }

  inline uint64_t mod_s(Type type, uint64_t a, uint64_t b) {
    uint64_t shift = 64 - type_width(type);
    return uint64_t((int64_t(a << shift) >> shift) % (int64_t(b << shift) >> shift)) & type_mask(type);
  }

  inline bool lt_s(Type type, uint64_t a, uint64_t b) {
    uint64_t shift = 64 - type_width(type);
    return int64_t(a << shift) < int64_t(b << shift);
  }

  inline uint64_t bit_reverse(Type type, uint64_t value) {
    value = __builtin_bswap64(value);
    value = ((value >> 4) & 0x0f0f0f0f0f0f0f0full) | ((value & 0x0f0f0f0f0f0f0f0full) << 4);
    value = ((value >> 2) & 0x3333333333333333ull) | ((value & 0x3333333333333333ull) << 2);
    value = ((value >> 1) & 0x5555555555555555ull) | ((value & 0x5555555555555555ull) << 1);
    return value >> (64 - type_width(type));
  }

  inline Type int_type_of_width(size_t width) {
    switch (width) {
      case 1: return Type::Bool;
      case 8: return Type::Int8;
      case 16: return Type::Int16;
      case 32: return Type::Int32;
      case 64: return Type::Int64;
      default: assert(false && "Unknown integer width"); return Type::Int32;
    }
  }

  inline Type int_type_of_size(size_t size) {
    return int_type_of_width(size * 8);
  }

  template <class T, class S>
  inline T bit_cast(S value) {
    static_assert(sizeof(T) == sizeof(S));
    return *(T*) &value;
  }

  enum class BlockOrdering {
    None,
    Dominator, // if a dominates b then a < b
    Natural, // Topological sort except for backedges in natural loops
    Topological // Full topological sort
  };
}

namespace metajit {
  inline const char* to_string(Type type) {
    static const char* names[] = {
      "Void",
      "Bool",
      "Int8", "Int16", "Int32", "Int64",
      "Float32", "Float64",
      "Ptr"
    };
    return names[(size_t) type];
  }
}

std::ostream& operator<<(std::ostream& stream, metajit::Type type) {
  stream << metajit::to_string(type);
  return stream;
}

template <>
struct std::hash<metajit::Type> {
  size_t operator()(const metajit::Type& type) const {
    return std::hash<size_t>()((size_t) type);
  }
};

std::ostream& operator<<(std::ostream& stream, lwir::Span<const char> span) {
  stream << std::string(span.data(), span.size());
  return stream;
}

template <class T>
metajit::PrettyStream& operator<<(metajit::PrettyStream& stream, const T& value) {
  stream.ostream() << value;
  return stream;
}

std::ostream& operator<<(std::ostream& stream, metajit::BlockOrdering ordering) {
  static const char* names[] = {
    "None",
    "Dominator",
    "Natural",
    "Topological"
  };
  stream << names[(size_t) ordering];
  return stream;
}

namespace metajit {
  class Value {
  private:
    Type _type;
  public:
    Value(Type type): _type(type) {}
    virtual ~Value() {}

    Type type() const { return _type; }

    virtual void write_arg(PrettyStream& stream) const = 0;
    virtual void write_arg_json(std::ostream& stream) const = 0;

    void write_arg(std::ostream& stream) const {
      PlainPrettyStream plain_stream(stream);
      write_arg(plain_stream);
    }

    virtual bool equals(const Value* other) const = 0;
    virtual size_t hash() const = 0;

    virtual bool is_inst() const { return false; }
    virtual bool is_named() const { return false; }
  };

  class Const final: public Value {
  private:
    uint64_t _value = 0;
  public:
    Const(Type type, uint64_t value): Value(type), _value(value) {
      assert(type != Type::Void);
      assert((value & ~type_mask(type)) == 0);
    }
    uint64_t value() const { return _value; }

    void write_arg(PrettyStream& stream) const override {
      stream << Highlight::Constant << _value << ":" << type() << Highlight::None;
    }

    void write_arg_json(std::ostream& stream) const override {
      stream << "{";
      stream << "\"kind\": \"Const\", ";
      stream << "\"type\": \"" << type() << "\", ";
      stream << "\"value\": " << _value;
      stream << "}";
    }

    bool equals(const Value* other) const override {
      if (typeid(*this) != typeid(*other)) {
        return false;
      }

      const Const* const_other = (const Const*) other;
      return type() == const_other->type() &&
             value() == const_other->value();
    }

    size_t hash() const override {
      return lwir::hash_16_bytes(static_cast<uint64_t>(type()), _value);
    }
  };

  class Poison final: public Value {
  public:
    Poison(Type type): Value(type) {
      assert(type != Type::Void);
    }

    void write_arg(PrettyStream& stream) const override {
      stream << Highlight::Constant << "poison:" << type() << Highlight::None;
    }

    void write_arg_json(std::ostream& stream) const override {
      stream << "{";
      stream << "\"kind\": \"Poison\", ";
      stream << "\"type\": \"" << type() << "\"";
      stream << "}";
    }

    bool equals(const Value* other) const override {
      if (typeid(*this) != typeid(*other)) {
        return false;
      }

      const Poison* poison_other = (const Poison*) other;
      return type() == poison_other->type();
    }

    size_t hash() const override {
      return std::hash<Type>()(type()) ^ std::hash<size_t>()(2);
    }
  };

  // Resolved at link time, e.g. for external functions or global variables
  class Symbol final: public Value {
  private:
    lwir::Span<const char> _symbol;
  public:
    Symbol(Type type, const lwir::Span<const char>& symbol): Value(type), _symbol(symbol) {
      assert(type != Type::Void);
    }

    const lwir::Span<const char>& symbol() const { return _symbol; }

    void write_arg(PrettyStream& stream) const override {
      stream << Highlight::Constant << "@" << _symbol << ":" << type() << Highlight::None;
    }

    void write_arg_json(std::ostream& stream) const override {
      stream << "{";
      stream << "\"kind\": \"Symbol\", ";
      stream << "\"type\": \"" << type() << "\", ";
      stream << "\"symbol\": \"" << escape_json(std::string(_symbol.data(), _symbol.size())) << "\"";
      stream << "}";
    }

    bool equals(const Value* other) const override {
      if (typeid(*this) != typeid(*other)) {
        return false;
      }

      const Symbol* symbol_other = (const Symbol*) other;
      return type() == symbol_other->type() &&
             _symbol.size() == symbol_other->_symbol.size() &&
             std::memcmp(_symbol.data(), symbol_other->_symbol.data(), _symbol.size()) == 0;
    }

    size_t hash() const override {
      size_t result = std::hash<Type>()(type()) ^ std::hash<size_t>()(3);
      for (char chr : _symbol) {
        result = result * 31 + std::hash<char>()(chr);
      }
      return result;
    }
  };

  enum class CallConv;

  class Intrinsic final: public Value {
  private:
    lwir::Span<const char> _name;
    CallConv _call_conv;
    std::vector<Type> _args;
    Type _ret;
    bool _variadic;

    Intrinsic(const char* name, CallConv call_conv, std::vector<Type> args,
              Type ret, bool variadic = false):
        Value(Type::Ptr),
        _name(name, std::strlen(name)),
        _call_conv(call_conv),
        _args(std::move(args)),
        _ret(ret),
        _variadic(variadic) {}

    Intrinsic(const Intrinsic&) = delete;
    Intrinsic& operator=(const Intrinsic&) = delete;
  public:
    lwir::Span<const char> name() const { return _name; }
    CallConv call_conv() const { return _call_conv; }
    const std::vector<Type>& args() const { return _args; }
    Type ret() const { return _ret; }
    bool variadic() const { return _variadic; }

    void write_arg(PrettyStream& stream) const override {
      stream << Highlight::Constant << "@intrinsic::" << _name << Highlight::None;
    }

    void write_arg_json(std::ostream& stream) const override {
      stream << "{";
      stream << "\"kind\": \"Intrinsic\", ";
      stream << "\"name\": \"" << escape_json(std::string(_name.data(), _name.size())) << "\"";
      stream << "}";
    }

    bool equals(const Value* other) const override {
      if (typeid(*this) != typeid(*other)) {
        return false;
      }

      const Intrinsic* intrinsic_other = (const Intrinsic*) other;
      return _name.size() == intrinsic_other->_name.size() &&
             std::memcmp(_name.data(), intrinsic_other->_name.data(), _name.size()) == 0;
    }

    size_t hash() const override {
      size_t result = std::hash<Type>()(type()) ^ std::hash<size_t>()(4);
      for (char chr : _name) {
        result = result * 31 + std::hash<char>()(chr);
      }
      return result;
    }

    static Intrinsic* const memset;
    static Intrinsic* const memcpy;
    static Intrinsic* const write_closure;
  };

  class Context {
  private:
    Allocator _allocator;
  public:
    Context() {}

    Allocator& allocator() { return _allocator; }

    Const* build_const(Type type, uint64_t value) {
      return new (_allocator.alloc<Const>()) Const(type, value & type_mask(type));
    }

    Poison* build_poison(Type type) {
      return new (_allocator.alloc<Poison>()) Poison(type);
    }

    const char* alloc_string(const std::string& string) {
      char* data = (char*) _allocator.alloc(string.size() + 1, alignof(char));
      std::copy(string.data(), string.data() + string.size(), data);
      data[string.size()] = '\0';
      return data;
    }

    lwir::Span<const char> alloc_string_span(const std::string& string) {
      const char* data = alloc_string(string);
      return lwir::Span<const char>(data, string.size());
    }

    Symbol* build_symbol(Type type, const std::string& symbol) {
      return new (_allocator.alloc<Symbol>()) Symbol(type, alloc_string_span(symbol));
    }
  };

  class Block;
  
  template<class T>
  class NameMap;

  template<class T>
  class BlockMap;

  class NamedValue : public Value {
  private:
    size_t _name = 0;
  public:
    NamedValue(Type type): Value(type) {}

    size_t name() const { return _name; }
    void set_name(size_t name) { _name = name; }

    void write_arg(PrettyStream& stream) const override {
      stream << Highlight::Value << '%' << _name << Highlight::None;
    }

    void write_arg_json(std::ostream& stream) const override {
      stream << _name;
    }

    using Value::write_arg;

    bool is_named() const override {
      return true;
    }
  };

  using AliasingGroup = int32_t;

  class Inst: public NamedValue, public lwir::LinkedListItem<Inst> {
  private:
    lwir::Span<Value*> _args;
  public:
    Inst(Type type, const lwir::Span<Value*>& args):
      NamedValue(type), _args(args) {}

    const lwir::Span<Value*>& args() const { return _args; }
    void set_args(const lwir::Span<Value*>& args) { _args = args; }

    size_t arg_count() const { return _args.size(); }
    Value* arg(size_t index) const { return _args.at(index); }

    void set_arg(size_t index, Value* value) {
      assert(index < _args.size());
      assert(!value || !_args.at(index) || value->type() == _args.at(index)->type());
      _args[index] = value;
    }

    void substitute_args(NameMap<Value*>& substs);
    void substitute_args_iterated(NameMap<Value*>& substs);
    void substitute_args_iterated(std::map<Value*, Value*>& substs);

    void substitute_blocks(BlockMap<Block*>& substs);
    void substitute_blocks(const std::map<Block*, Block*>& substs);

    void substitute_args(const std::map<Value*, Value*>& substs) {
      for (size_t it = 0; it < arg_count(); it++) {
        Value* argument = arg(it);
        if (argument && substs.find(argument) != substs.end()) {
          set_arg(it, substs.at(argument));
        }
      }
    }

    virtual void write(PrettyStream& stream) const = 0;
    virtual void write_json(std::ostream& stream) const = 0;

    void write(std::ostream& stream) const {
      PlainPrettyStream plain_stream(stream);
      write(plain_stream);
    }

    void write_args(PrettyStream& stream, bool& is_first) const {
      for (Value* arg : _args) {
        if (is_first) {
          is_first = false;
        } else {
          stream << ", ";
        }
        if (arg == nullptr) {
          stream << "<NULL>";
        } else {
          arg->write_arg(stream);
        }
      }
    }

    void write_args_json(std::ostream& stream) const {
      stream << "[";
      bool is_first = true;
      for (Value* arg : _args) {
        if (is_first) {
          is_first = false;
        } else {
          stream << ", ";
        }

        if (arg == nullptr) {
          stream << "null";
        } else {
          arg->write_arg_json(stream);
        }
      }
      stream << "]";
    }

    void write_stmt(PrettyStream& stream) const {
      if (type() != Type::Void) {
        write_arg(stream);
        stream << " = ";
      }
      write(stream);
    }

    std::optional<AliasingGroup> maybe_aliasing() const;
    bool is_volatile() const;
    bool has_side_effect() const;
    bool could_trap() const;
    bool is_terminator() const;
    bool is_commutative() const;
    std::vector<Block*> successor_blocks() const;

    bool is_inst() const override { return true; }
  };

  class Arg: public NamedValue {
  private:
    size_t _index = 0;
  public:
    Arg(Type type, size_t index):
      NamedValue(type), _index(index) {}

    size_t index() const { return _index; }

    void write_json(std::ostream& stream) const {
      stream << "{";
      stream << "\"kind\": \"Arg\", ";
      stream << "\"name\": " << name() << ", ";
      stream << "\"type\": \"" << type() << "\", ";
      stream << "\"index\": " << _index;
      stream << "}";
    }

    bool equals(const Value* other) const override {
      if (typeid(*this) != typeid(*other)) {
        return false;
      }

      const Arg* arg_other = (const Arg*) other;
      return type() == arg_other->type() &&
             index() == arg_other->index();
    }

    size_t hash() const override {
      return std::hash<size_t>()(_index);
    }
  };

  struct InfoWriter {
  public:
    using InstFn = std::function<void(std::ostream&, Inst*)>;
    using BlockFn = std::function<void(std::ostream&, Block*)>;

    InstFn inst = nullptr;
    BlockFn block = nullptr;

    InfoWriter() {}
    InfoWriter(const InstFn& _inst): inst(_inst) {}
  };

  class Block: public lwir::LinkedListItem<Block> {
  private:
    lwir::Span<Arg*> _args;
    lwir::LinkedList<Inst> _insts;
    size_t _name = 0;
  public:
    Block() {}
    Block(const lwir::Span<Arg*>& args): _args(args) {}

    auto begin() { return _insts.begin(); }
    auto end() { return _insts.end(); }

    auto rbegin() { return _insts.rbegin(); }
    auto rend() { return _insts.rend(); }

    auto range() { return _insts.range(); }
    auto rev_range() { return _insts.rev_range(); }

    bool empty() const { return _insts.empty(); }

    const lwir::Span<Arg*>& args() const { return _args; }
    void set_args(const lwir::Span<Arg*>& args) { _args = args; }

    Arg* arg(size_t index) const { return _args.at(index); }
    void set_arg(size_t index, Arg* arg) { _args[index] = arg; }

    size_t name() const { return _name; }
    void set_name(size_t name) { _name = name; }

    void insert_before(Inst* before, Inst* inst) {
      _insts.insert_before(before, inst);
    }

    void add(Inst* inst) { _insts.add(inst); }
    void add(Inst* first, Inst* last) { _insts.add(first, last); }
    
    void remove(Inst* inst) { _insts.remove(inst); }
    void remove(Inst* first, Inst* last) { _insts.remove(first, last); }

    Inst* terminator() const;
    std::vector<Block*> successors() const;

    void autoname(size_t& next_name) {
      for (Arg* arg : _args) {
        arg->set_name(next_name++);
      }

      for (Inst* inst : _insts) {
        inst->set_name(next_name++);
      }
    }

    void write_header(PrettyStream& stream) {
      stream << "b" << _name;
      if (_args.size() > 0) {
        stream << "(";
        bool is_first = true;
        for (Arg* arg : _args) {
          if (is_first) {
            is_first = false;
          } else {
            stream << ", ";
          }
          arg->write_arg(stream);
          stream << ": " << Highlight::Type << arg->type() << Highlight::None;
        }
        stream << ")";
      }
      stream << ":";
    }

    void write(PrettyStream& stream, InfoWriter* info_writer = nullptr) {
      write_header(stream);
      if (info_writer && info_writer->block) {
        stream << " ; ";
        info_writer->block(stream, this);
      }
      stream << '\n';
      for (Inst* inst : _insts) {
        stream << "  ";
        inst->write_stmt(stream);
        if (info_writer && info_writer->inst) {
          stream << " ; ";
          info_writer->inst(stream, inst);
        }
        stream << '\n';
      }
    }

    void write_arg(PrettyStream& stream) {
      stream << 'b' << _name;
    }

    void write_arg(std::ostream& stream) {
      PlainPrettyStream plain_stream(stream);
      write_arg(plain_stream);
    }

    void write_json(std::ostream& stream) {
      stream << "{";
      stream << "\"name\": " << _name << ", ";
      stream << "\"args\": [";
      bool is_first = true;
      for (Arg* arg : _args) {
        if (is_first) {
          is_first = false;
        } else {
          stream << ", ";
        }
        arg->write_json(stream);
      }
      stream << "], ";
      stream << "\"insts\": [";
      is_first = true;
      for (Inst* inst : _insts) {
        if (is_first) {
          is_first = false;
        } else {
          stream << ", ";
        }
        inst->write_json(stream);
      }
      stream << "]";
      stream << "}";
    }

    template <class Fn>
    void filter_inplace(Fn fn) {
      for (auto it = begin(); it != end(); ) {
        Inst* inst = *it;
        if (fn(inst)) {
          it++;
        } else {
          it = it.erase();
        }
      }
    }
  };

  template <class Self, class T = uint32_t>
  class BaseFlags: public lwir::BaseFlags<Self, T> {
  public:
    using lwir::BaseFlags<Self, T>::BaseFlags;

    void write(PrettyStream& stream) const {
      stream << "{";
      bool is_first = true;
      for (const char* name : this->names()) {
        if (!is_first) { stream << ", "; }
        is_first = false;
        stream << Highlight::Constant << name << Highlight::None;
      }
      stream << "}";
    }
  };

  class LoadFlags final: public BaseFlags<LoadFlags> {
  public:
    enum : uint32_t {
      None = 0,
      // Pure function of the address
      Pure = 1 << 0,
      // Guaranteed to be in bounds of an allocation, so will not trap
      InBounds = 1 << 1,
      // The value of this load is known at section entry
      EntryPromoted = 1 << 2,
      Unaligned = 1 << 3,
      Volatile = 1 << 4,
    };

    using BaseFlags<LoadFlags>::BaseFlags;

    constexpr static const char* NAMES[] = {
      "Pure",
      "InBounds",
      "EntryPromoted",
      "Unaligned",
      "Volatile",
    };

    constexpr static size_t COUNT = 5;
  };

  class StoreFlags final: public BaseFlags<StoreFlags> {
  public:
    enum : uint32_t {
      None = 0,
      Unaligned = 1 << 0,
      Volatile = 1 << 1,
    };

    using BaseFlags<StoreFlags>::BaseFlags;

    constexpr static const char* NAMES[] = {"Unaligned", "Volatile"};
    constexpr static size_t COUNT = 2;
  };

  class CallFlags final: public BaseFlags<CallFlags> {
  public:
    enum : uint32_t {
      None = 0,
      // Pure function of the arguments
      Pure = 1 << 0,
      Idempotent = 1 << 1,
      // Require a tail call with no additional stack frame.
      MustTail = 1 << 2,
      // Pointer arguments do not escape through the call.
      NoEscape = 1 << 3,
      // Memory accessed through pointer arguments is read-only. Globals may still be read or written.
      ArgsReadOnly = 1 << 4,
    };

    using BaseFlags<CallFlags>::BaseFlags;

    constexpr static const char* NAMES[] = {
      "Pure",
      "Idempotent",
      "MustTail",
      "NoEscape",
      "ArgsReadOnly",
    };

    constexpr static size_t COUNT = 5;
  };

  enum class MetadataKind : uint32_t {
    LifetimeStart,
    LifetimeEnd,
    LoopBound
  };

  enum class CallConv {
    Default,
    PreserveNone
  };

  inline Intrinsic* const Intrinsic::memset = new Intrinsic(
    "memset",
    CallConv::Default,
    {Type::Ptr, Type::Int8, Type::Int64},
    Type::Void
  );
  inline Intrinsic* const Intrinsic::memcpy = new Intrinsic(
    "memcpy",
    CallConv::Default,
    {Type::Ptr, Type::Ptr, Type::Int64},
    Type::Void
  );
  inline Intrinsic* const Intrinsic::write_closure = new Intrinsic(
    "write_closure",
    CallConv::Default,
    {Type::Ptr},
    Type::Void,
    true
  );
}

#define define_flags_overloads(Flags) \
  template <> \
  struct std::hash<Flags> { \
    size_t operator()(const Flags& flags) const { \
      return std::hash<uint32_t>()((uint32_t) flags); \
    } \
  }; \
  \
  std::ostream& operator<<(std::ostream& stream, Flags flags) { \
    metajit::PlainPrettyStream plain_stream(stream); \
    flags.write(plain_stream); \
    return stream; \
  } \
  \
  metajit::PrettyStream& operator<<(metajit::PrettyStream& stream, const Flags& flags) { \
    flags.write(stream); \
    return stream; \
  }

define_flags_overloads(metajit::LoadFlags)
define_flags_overloads(metajit::StoreFlags)
define_flags_overloads(metajit::CallFlags)

#undef define_flags_overloads

std::ostream& operator<<(std::ostream& stream, metajit::CallConv call_conv) {
  static const char* names[] = {
    "Default",
    "PreserveNone"
  };
  stream << names[(size_t) call_conv];
  return stream;
}

template <>
struct std::hash<metajit::CallConv> {
  size_t operator()(const metajit::CallConv& call_conv) const {
    return std::hash<size_t>()((size_t) call_conv);
  }
};

metajit::PrettyStream& operator<<(metajit::PrettyStream& stream, const metajit::CallConv& call_conv) {
  stream.ostream() << call_conv;
  return stream;
}

std::ostream& operator<<(std::ostream& stream, metajit::MetadataKind kind) {
  switch (kind) {
    case metajit::MetadataKind::LifetimeStart: return stream << "LifetimeStart";
    case metajit::MetadataKind::LifetimeEnd: return stream << "LifetimeEnd";
    case metajit::MetadataKind::LoopBound: return stream << "LoopBound";
  }
  return stream << static_cast<uint32_t>(kind);
}

metajit::PrettyStream& operator<<(metajit::PrettyStream& stream, metajit::MetadataKind kind) {
  stream.ostream() << kind;
  return stream;
}

namespace metajit {
  /* ${insts} */

  inline bool is_lifetime_marker(Inst* inst) {
    if (dynmatch(MetadataInst, metadata, inst)) {
      return metadata->kind() == MetadataKind::LifetimeStart ||
             metadata->kind() == MetadataKind::LifetimeEnd;
    }
    return false;
  }

  inline size_t add_record_field(size_t& size, Type type) {
    size_t field_size = type_size(type);
    assert(field_size != 0);
    size_t offset = (size + field_size - 1) & ~(field_size - 1);
    size = offset + field_size;
    return offset;
  }

  bool Inst::is_commutative() const {
    return /* ${commutative_checks} */;
  }

  std::optional<AliasingGroup> Inst::maybe_aliasing() const {
    if (dynmatch(const LoadInst, load, this)) {
      return load->aliasing();
    } else if (dynmatch(const CondLoadInst, load, this)) {
      return load->aliasing();
    } else if (dynmatch(const StoreInst, store, this)) {
      return store->aliasing();
    } else if (dynmatch(const CondStoreInst, store, this)) {
      return store->aliasing();
    } else if (dynmatch(const CallInst, call, this)) {
      return call->aliasing();
    }
    return std::nullopt;
  }

  bool Inst::is_volatile() const {
    if (dynmatch(const LoadInst, load, this)) {
      return load->flags().has(LoadFlags::Volatile);
    } else if (dynmatch(const StoreInst, store, this)) {
      return store->flags().has(StoreFlags::Volatile);
    } else if (dynmatch(const CondLoadInst, load, this)) {
      return load->flags().has(LoadFlags::Volatile);
    } else if (dynmatch(const CondStoreInst, store, this)) {
      return store->flags().has(StoreFlags::Volatile);
    }
    return false;
  }

  bool Inst::has_side_effect() const {
    if (dynmatch(const CallInst, call, this)) {
      return !call->flags().has(CallFlags::Pure) || call->flags().has(CallFlags::MustTail);
    }
    return is_volatile() ||
           dynamic_cast<const StoreInst*>(this) ||
           dynamic_cast<const CondStoreInst*>(this) ||
           dynamic_cast<const ReentryPointInst*>(this);
  }

  bool Inst::could_trap() const {
    if (dynmatch(const LoadInst, load, this)) {
      return !load->flags().has(LoadFlags::InBounds);
    } else if (dynmatch(const CondLoadInst, load, this)) {
      return !load->flags().has(LoadFlags::InBounds);
    } else if (dynamic_cast<const DivSInst*>(this) ||
               dynamic_cast<const DivUInst*>(this) ||
               dynamic_cast<const ModSInst*>(this) ||
               dynamic_cast<const ModUInst*>(this)) {
      if (dynmatch(Const, divisor, arg(1))) {
        bool is_signed = dynamic_cast<const DivSInst*>(this) ||
                         dynamic_cast<const ModSInst*>(this);
        if (is_signed && divisor->value() == type_mask(type())) {
          return true;
        }
        return divisor->value() == 0;
      }
      return true;
    } else if (dynamic_cast<const StoreInst*>(this) ||
               dynamic_cast<const CondStoreInst*>(this) ||
               dynamic_cast<const CallInst*>(this)) {
      return true;
    } else {
      return false;
    }
  }

  bool Inst::is_terminator() const {
    return dynamic_cast<const BranchInst*>(this) ||
           dynamic_cast<const JumpInst*>(this) ||
           dynamic_cast<const ExitInst*>(this);
  }

  std::vector<Block*> Inst::successor_blocks() const {
    if (dynmatch(const BranchInst, branch, this)) {
      return { branch->true_block(), branch->false_block() };
    } else if (dynmatch(const JumpInst, jump, this)) {
      return { jump->block() };
    } else {
      return {};
    }
  }

  Inst* Block::terminator() const {
    if (!_insts.empty() && _insts.last()->is_terminator()) {
      return _insts.last();
    } else {
      return nullptr;
    }
  }

  std::vector<Block*> Block::successors() const {
    if (Inst* terminator = this->terminator()) {
      return terminator->successor_blocks();
    } else {
      return {};
    }
  }

  inline XorInst* is_not(Value* value) {
    if (dynmatch(XorInst, xor_inst, value)) {
      if (dynmatch(Const, const_arg, xor_inst->arg(1))) {
        if (const_arg->value() == type_mask(value->type())) {
          return xor_inst;
        }
      }
    }
    return nullptr;
  }

  class Section {
  private:
    Context& _context;
    Allocator& _allocator;
    lwir::LinkedList<Block> _blocks;
    BlockOrdering _ordering = BlockOrdering::Natural;
    size_t _block_count = 0;
    size_t _name_count = 0;
  public:
    Section(Context& context, Allocator& allocator):
      _context(context), _allocator(allocator) {}

    Context& context() const { return _context; }
    Allocator& allocator() const { return _allocator; }

    auto begin() { return _blocks.begin(); }
    auto end() { return _blocks.end(); }

    Block* entry() const { return _blocks.first(); }

    auto range() { return _blocks.range(); }
    auto rev_range() { return _blocks.rev_range(); }

    BlockOrdering ordering() const { return _ordering; }
    void set_ordering(BlockOrdering ordering) { _ordering = ordering; }

    size_t block_count() const { return _block_count; }
    size_t name_count() const { return _name_count; }

    void add(Block* block) { _blocks.add(block); }
    void remove(Block* block) { _blocks.remove(block); }

    void insert_before(Block* before, Block* block) {
      _blocks.insert_before(before, block);
    }

    void autoname() {
      _name_count = 0;
      _block_count = 0;
      for (Block* block : _blocks) {
        block->set_name(_block_count++);
        block->autoname(_name_count);
      }
    }

    void order_blocks(BlockOrdering target_ordering = BlockOrdering::Natural);

    void write(PrettyStream& stream, InfoWriter* info_writer = nullptr) {
      autoname();
      
      stream << "section {\n";
      for (Block* block : _blocks) {
        block->write(stream, info_writer);
      }
      stream << "}\n";
    }

    void write(std::ostream& stream, InfoWriter* info_writer = nullptr) {
      PlainPrettyStream plain_stream(stream);
      write(plain_stream, info_writer);
    }

    void write_json(std::ostream& stream) {
      autoname();

      stream << "{";
      stream << "\"blocks\": [";
      bool is_first = true;
      for (Block* block : _blocks) {
        if (is_first) {
          is_first = false;
        } else {
          stream << ", ";
        }
        block->write_json(stream);
      }
      stream << "]";
      stream << "}";
    }

    bool verify(std::ostream& errors);
  };

  class Builder {
  private:
    Section* _section = nullptr;
    Block* _block = nullptr;
    Inst* _before = nullptr;
    size_t _next_name = 0;
  public:
    Builder(Section* section): _section(section), _next_name(section->name_count()) {}

    Section* section() const { return _section; }
    Block* block() const { return _block; }
    Inst* before() const { return _before; }

    size_t next_name() const { return _next_name; }
    void set_next_name(size_t next_name) { _next_name = next_name; }
    void set_next_name() { _next_name = _section->name_count(); }

    void move_to(Block* block, Inst* before) {
      _block = block;
      _before = before;
    }

    void move_to_end(Block* block) {
      _block = block;
      _before = nullptr;
    }

    void move_to_begin(Block* block) {
      _block = block;
      _before = block->empty() ? nullptr : *block->begin();
    }

    void move_prev() {
      if (_before) {
        _before = _before->prev();
      } else {
        _before = *_block->rbegin();
      }
    }

    void move_next() {
      if (_before) {
        _before = _before->next();
      }
    }

    void move_before(Block* block, Inst* inst) {
      _block = block;
      _before = inst;
    }

    void move_after(Block* block, Inst* inst) {
      move_before(block, inst->next());  
    }

    Arg* entry_arg(size_t index) const {
      return _section->entry()->arg(index);
    }

    void insert_named(Inst* inst) {
      _block->insert_before(_before, inst);
    }

    void insert(Inst* inst) {
      inst->set_name(_next_name++);
      insert_named(inst);
    }

    template <class T>
    lwir::Span<T> alloc_span(size_t count) {
      T* data = (T*) _section->allocator().alloc(sizeof(T) * count, alignof(T));
      return lwir::Span<T>(data, count);
    }

    template <class T>
    lwir::Span<T> alloc_span(const std::vector<T>& data) {
      return alloc_span<T>(data.size()).copy_from(data.begin(), data.end());
    }

    Arg* alloc_arg(Type type, size_t index) {
      Arg* arg = new (_section->allocator().alloc<Arg>()) Arg(type, index);
      arg->set_name(_next_name++);
      return arg;
    }

    Block* alloc_block() {
      return new (_section->allocator().alloc<Block>()) Block();
    }

    Block* alloc_block(size_t arg_count) {
      Block* block = (Block*) _section->allocator().alloc(
        sizeof(Block) + sizeof(Arg*) * arg_count, alignof(Block)
      );
      return new (block) Block(lwir::Span<Arg*>::trailing<Block>(block, arg_count).zeroed());
    }

    Block* alloc_block(const lwir::Span<Type>& arg_types) {
      Block* block = (Block*) _section->allocator().alloc(
        sizeof(Block) + sizeof(Arg*) * arg_types.size(), alignof(Block)
      );
      lwir::Span<Arg*> args = lwir::Span<Arg*>::trailing<Block>(block, arg_types.size());
      for (size_t it = 0; it < arg_types.size(); it++) {
        args[it] = alloc_arg(arg_types[it], it);
      }
      return new (block) Block(args);
    }

    Block* alloc_block(const lwir::Span<Arg*>& args) {
      Block* block = (Block*) _section->allocator().alloc(
        sizeof(Block) + sizeof(Arg*) * args.size(), alignof(Block)
      );
      lwir::Span<Arg*> trailing_args = lwir::Span<Arg*>::trailing<Block>(block, args.size());
      for (size_t it = 0; it < args.size(); it++) {
        trailing_args[it] = args[it];
      }
      return new (block) Block(trailing_args);
    }

    Block* alloc_block(const std::vector<Type>& arg_types) {
      return alloc_block(lwir::Span<Type>((Type*) arg_types.data(), arg_types.size())); 
    }

    Block* alloc_block(const std::vector<Arg*>& args) {
      return alloc_block(lwir::Span<Arg*>((Arg**) args.data(), args.size())); 
    }

    #define define_build_block(arg_type, arg_name) \
      Block* build_block(arg_type arg_name) { \
        Block* block = alloc_block(arg_name); \
        _section->add(block); \
        return block; \
      } \
      Block* build_block_before(Block* before, arg_type arg_name) { \
        Block* block = alloc_block(arg_name); \
        _section->insert_before(before, block); \
        return block; \
      } \
      Block* build_block_after(Block* after, arg_type arg_name) { \
        Block* block = alloc_block(arg_name); \
        if (after->next()) { \
          _section->insert_before(after->next(), block); \
        } else { \
          _section->add(block); \
        } \
        return block; \
      }
    
    define_build_block(size_t, arg_count)
    define_build_block(const lwir::Span<Type>&, arg_types)
    define_build_block(const std::vector<Type>&, arg_types)
    define_build_block(const lwir::Span<Arg*>&, arg_types)
    define_build_block(const std::vector<Arg*>&, arg_types)

    #undef define_build_block

    Block* build_block() { return build_block(0); }
    Block* build_block_before(Block* before) { return build_block_before(before, 0); }
    Block* build_block_after(Block* before) { return build_block_after(before, 0); }

    Const* build_const(Type type, uint64_t value) {
      return _section->context().build_const(type, value);
    }

    Const* build_const_fast(Type type, uint64_t value) {
      Const* constant = _section->allocator().alloc<Const>();
      new (constant) Const(type, value);
      return constant;
    }

    #define define_build_const(name) \
      Const* name(float32_t value) { \
        return name(Type::Float32, (uint64_t) *(uint32_t*) &value); \
      } \
      Const* name(float64_t value) { \
        return name(Type::Float64, *(uint64_t*) &value); \
      }

    define_build_const(build_const)
    define_build_const(build_const_fast)

    #undef define_build_const

    Poison* build_poison(Type type) {
      return _section->context().build_poison(type);
    }

    Symbol* build_symbol(Type type, const std::string& symbol) {
      return _section->context().build_symbol(type, symbol);
    }

    /* ${builder} */

    StoreInst* build_store(Value* ptr, Value* value, AliasingGroup aliasing, uint64_t offset) {
      return build_store(ptr, value, StoreFlags::None, aliasing, offset);
    }

    #include "generated.inc.hpp"

    ShlInst* build_shl(Value* a, size_t shift) {
      assert(shift <= type_size(a->type()) * 8);
      return build_shl(a, build_const(a->type(), shift));
    }

    CommentInst* build_comment(const std::string& text) {
      return build_comment(_section->context().alloc_string(text));
    }

    MetadataInst* build_metadata(const lwir::Span<Value*>& args, MetadataKind kind) {
      MetadataInst* metadata = build_metadata(args.size(), kind);
      for (size_t i = 0; i < args.size(); i++) {
        metadata->set_arg(i, args[i]);
      }
      return metadata;
    }

    JumpInst* build_jump(Block* block, const lwir::Span<Value*>& args) {
      JumpInst* jump = build_jump(args.size(), block);
      for (size_t it = 0; it < args.size(); it++) {
        jump->set_arg(it, args[it]);
      }
      return jump;
    }

    JumpInst* build_jump(Block* block, const std::vector<Value*>& args) {
      return build_jump(block, lwir::Span<Value*>((Value**) args.data(), args.size()));
    }

    JumpInst* build_jump(Block* block) {
      return build_jump(0, block);
    }

    CallInst* build_call(Value* callee,
                         Type type,
                         const lwir::Span<Value*>& args,
                         CallConv call_conv = CallConv::Default,
                         CallFlags call_flags = CallFlags::None,
                         AliasingGroup aliasing = 0) {
      CallInst* call = build_call(callee, args.size(), type, call_conv, call_flags, aliasing);
      for (size_t it = 0; it < args.size(); it++) {
        call->set_arg(it + 1, args[it]);
      }
      return call;
    }

    CallInst* build_call(Value* callee,
                         Type type,
                         const std::vector<Value*>& args,
                         CallConv call_conv = CallConv::Default,
                         CallFlags call_flags = CallFlags::None,
                         AliasingGroup aliasing = 0) {
      return build_call(callee, type, lwir::Span<Value*>((Value**) args.data(), args.size()), call_conv, call_flags, aliasing);
    }

    AllocaInst* build_alloca(Type type) {
      return build_alloca(type_size(type), type_size(type));
    }

    void add_args_to_block(Block* block, const std::vector<Arg*>& args) {
      lwir::Span<Arg*> new_args = alloc_span<Arg*>(block->args().size() + args.size());
      std::copy(block->args().begin(), block->args().end(), new_args.begin());
      std::copy(args.begin(), args.end(), new_args.begin() + block->args().size());
      block->set_args(new_args);
    }

    void add_args_to_jump(JumpInst* jump, const std::vector<Value*>& args) {
      lwir::Span<Value*> new_args = alloc_span<Value*>(jump->arg_count() + args.size());
      std::copy(jump->args().begin(), jump->args().end(), new_args.begin());
      std::copy(args.begin(), args.end(), new_args.begin() + jump->arg_count());
      jump->set_args(new_args);
    }

    template <class Fn>
    void add_args_to_terminator(Block* source, const Fn& fn) {
      Inst* terminator = source->terminator();
      if (dynmatch(JumpInst, jump, terminator)) {
        add_args_to_jump(jump, fn(jump->block()));
      } else if (dynmatch(BranchInst, branch, terminator)) {
        #define succ(name) { \
          std::vector<Value*> additional_args = fn(branch->name()); \
          if (!additional_args.empty()) { \
            Builder builder(_section); \
            Block* jump_block = builder.build_block_after(source); \
            jump_block->set_name(SIZE_MAX); \
            builder.move_to_end(jump_block); \
            builder.build_jump(branch->name(), additional_args); \
            branch->set_##name(jump_block); \
          } \
        }

        succ(true_block)
        succ(false_block)

        #undef succ
      }
    }

    bool is_always_equal(Value* a, Value* b) {
      if (a == b) {
        return true;
      } else if (a && b && a->type() == b->type()) {
        if (dynmatch(Const, const_a, a)) {
          if (dynmatch(Const, const_b, b)) {
            return const_a->value() == const_b->value();
          }
        }
      }

      return false;
    }

    // Folding

    Value* fold_not(Value* a) {
      return fold_xor(a, build_const(a->type(), type_mask(a->type())));
    }

    Value* _fold_eq(Value* a, Value* b) {
      if (a == b) {
        return build_const(Type::Bool, 1);
      }

      if (dynmatch(Const, const_a, a)) {
        if (dynmatch(Const, const_b, b)) {
          return build_const(Type::Bool, const_a->value() == const_b->value());
        }
      }

      if (!is_int_or_bool(a->type())) {
        if (dynmatch(SelectInst, left, a)) {
          if (dynamic_cast<Const*>(left->arg(1)) && dynamic_cast<Const*>(left->arg(2))) {
            if (dynamic_cast<Const*>(b)) {
              return fold_select(left->cond(), fold_eq(left->arg(1), b), fold_eq(left->arg(2), b));
            }
            if (dynmatch(SelectInst, right, b)) {
              if (right->cond() == left->cond() && dynamic_cast<Const*>(right->arg(1)) &&
                  dynamic_cast<Const*>(right->arg(2))) {
                return fold_select(left->cond(), fold_eq(left->arg(1), right->arg(1)),
                                   fold_eq(left->arg(2), right->arg(2)));
              }
            }
          }
        }
      }
      return build_eq(a, b);
    }

    Value* fold_ne(Value* a, Value* b) {
      return fold_not(fold_eq(a, b));
    }

    Value* fold_gt_s(Value* a, Value* b) {
      return fold_lt_s(b, a);
    }

    Value* fold_gt_u(Value* a, Value* b) {
      return fold_lt_u(b, a);
    }

    Value* fold_le_s(Value* a, Value* b) {
      return fold_not(fold_gt_s(a, b));
    }

    Value* fold_le_u(Value* a, Value* b) {
      return fold_not(fold_gt_u(a, b));
    }

    Value* fold_ge_s(Value* a, Value* b) {
      return fold_le_s(b, a);
    }

    Value* fold_ge_u(Value* a, Value* b) {
      return fold_le_u(b, a);
    }

    Value* _fold_select(Value* cond, Value* true_value, Value* false_value) {
      if (dynmatch(Const, const_cond, cond)) {
        if (const_cond->value() != 0) {
          return true_value;
        } else {
          return false_value;
        }
      } else if (is_always_equal(true_value, false_value)) {
        return true_value;
      }

      if (XorInst* not_cond = is_not(cond)) {
        // (cond ^ -1 ? a : b) => (cond ? b : a)
        cond = not_cond->arg(0);
        std::swap(true_value, false_value);
      }

      if (dynmatch(SelectInst, true_select, true_value)) {
        if (true_select->cond() == cond) {
          // (cond ? (cond ? a : b) : c) => (cond ? a : c)
          return fold_select(cond, true_select->arg(1), false_value);
        }
      }

      if (dynmatch(SelectInst, false_select, false_value)) {
        if (false_select->cond() == cond) {
          // (cond ? a : (cond ? b : c)) => (cond ? a : c)
          return fold_select(cond, true_value, false_select->arg(2));
        }
      }

      return build_select(cond, true_value, false_value);
    }

    Value* fold_add_ptr(Value* ptr, Value* offset) {
      if (dynmatch(Const, constant, offset)) {
        if (constant->value() == 0) {
          return ptr;
        } else if (dynmatch(AddPtrInst, add_ptr, ptr)) {
          if (dynmatch(Const, inner_const, add_ptr->offset())) {
            return build_add_ptr(
              add_ptr->ptr(),
              build_const(Type::Int64, inner_const->value() + constant->value())
            );
          }
        }
      }
      return build_add_ptr(ptr, offset);
    }

    Value* fold_add_ptr(Value* ptr, uint64_t offset) {
      if (offset == 0) {
        return ptr;
      }
      return fold_add_ptr(ptr, build_const(Type::Int64, offset));
    }

    Value* fold_add_ptr(Value* ptr, Value* index, size_t stride) {
      Value* offset = index;
      if (stride != 1) {
        offset = fold_mul(index, build_const(Type::Int64, stride));
      }
      return fold_add_ptr(ptr, offset);
    }

    Value* _fold_resize_x(Value* a, Type type) {
      if (dynmatch(Const, constant, a)) {
        return build_const(type, constant->value());
      }
      if (dynmatch(SelectInst, select, a)) {
        if (dynamic_cast<Const*>(select->arg(1)) && dynamic_cast<Const*>(select->arg(2))) {
          return fold_resize_u(a, type);
        }
      }
      return build_resize_x(a, type);
    }

    Value* fold_bit_cast(Value* a, Type type) {
      if (a->type() == type) {
        return a;
      }
      if (dynmatch(Const, constant, a)) {
        return build_const(type, constant->value());
      }
      if (dynmatch(BitCastInst, bit_cast, a)) {
        return fold_bit_cast(bit_cast->arg(0), type);
      }
      return build_bit_cast(a, type);
    }

    Value* fold_shl(Value* a, size_t shift) {
      assert(shift <= type_size(a->type()) * 8);
      return fold_shl(a, build_const(a->type(), shift));
    }

    Value* fold_shr_u(Value* a, size_t shift) {
      assert(shift <= type_size(a->type()) * 8);
      return fold_shr_u(a, build_const(a->type(), shift));
    }

    Value* fold_shr_s(Value* a, size_t shift) {
      assert(shift <= type_size(a->type()) * 8);
      return fold_shr_s(a, build_const(a->type(), shift));
    }

    Value* fold_jump(Block* block) {
      return build_jump(0, block);
    }

    Value* fold_branch(Value* cond, Block* true_block, Block* false_block) {
      if (XorInst* xor_inst = is_not(cond)) {
        // Branch !cond, a, b => Branch cond, b, a
        cond = xor_inst->arg(0);
        std::swap(true_block, false_block);
      }

      return build_branch(cond, true_block, false_block);
    }

    Value* fold_load(Value* ptr, Type type, LoadFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      return build_load(ptr, type, flags, aliasing, offset);
    }

    Value* fold_store(Value* ptr, Value* value, AliasingGroup aliasing, uint64_t offset) {
      return fold_store(ptr, value, StoreFlags::None, aliasing, offset);
    }

    Value* fold_store(Value* ptr, Value* value, StoreFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      return build_store(ptr, value, flags, aliasing, offset);
    }

    Value* fold_cond_load(Value* ptr, Value* enable, Type type, LoadFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (dynmatch(Const, constant, enable)) {
        if (constant->value()) {
          return fold_load(ptr, type, flags, aliasing, offset);
        }
        return build_poison(type);
      }

      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      return build_cond_load(ptr, enable, type, flags, aliasing, offset);
    }

    Value* fold_cond_store(Value* ptr, Value* value, Value* enable, StoreFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (dynmatch(Const, constant, enable)) {
        if (constant->value()) {
          return fold_store(ptr, value, flags, aliasing, offset);
        }
        return nullptr;
      }

      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      return build_cond_store(ptr, value, enable, flags, aliasing, offset);
    }

    Value* fold_promote(Value* a) {
      if (dynamic_cast<Const*>(a) || dynamic_cast<PromoteInst*>(a)) {
        return a;
      }

      return build_promote(a);
    }

  };

  struct Pointer {
    Value* base = nullptr;
    uint64_t offset;

    Pointer(): base(nullptr), offset(0) {}
    Pointer(Value* _base, uint64_t _offset): base(_base), offset(_offset) {}

    Pointer operator+(uint64_t other) const {
      if (base == nullptr) {
        return Pointer();
      }
      return Pointer(base, offset + other);
    }

    bool operator==(const Pointer& other) const {
      return base == other.base && offset == other.offset;
    }

    bool operator!=(const Pointer& other) const {
      return !(*this == other);
    }

    bool operator<(const Pointer& other) const {
      return base < other.base || (base == other.base && offset < other.offset);
    }
  };

  struct Interval {
    uint64_t offset;
    uint64_t size;

    Interval(uint64_t offset, Type type): offset(offset), size(type_size(type)) {}

    bool wraps() const {
      return UINT64_MAX - offset < size - 1;
    }

    bool intersects(const Interval& other) const {
      return other.offset - offset < size || offset - other.offset < other.size;
    }
  };

  template <class T>
  class ExpandingVector {
  private:
    std::vector<T> _data;
  public:
    ExpandingVector() {}

    size_t real_size() const { return _data.size(); }
    size_t set_min_real_size(size_t size) {
      if (_data.size() < size) {
        _data.resize(size);
      }
      return _data.size();
    }

    T& operator[](size_t index) {
      if (index >= _data.size()) {
        _data.resize(index + 1);
      }
      return _data[index];
    }

    auto begin() { return _data.begin(); }
    auto end() { return _data.end(); }
  };

  // A chain is a sequence of blocks where each block is the idom of the next one.
  // Chains essentially form extended basic blocks. Note that traces are chains.
  class Chain {
  private:
    std::vector<Block*> _blocks;
  public:
    Chain() {}
    Chain(const std::vector<Block*>& blocks): _blocks(blocks) {}

    size_t size() const { return _blocks.size(); }

    auto begin() const { return _blocks.begin(); }
    auto end() const { return _blocks.end(); }

    void add(Block* block) { _blocks.push_back(block); }
    void add(const Chain& other) {
      _blocks.insert(_blocks.end(), other._blocks.begin(), other._blocks.end());
    }

    Block* at(size_t index) const { return _blocks.at(index); }
    Block* front() const { return _blocks.front(); }
    Block* back() const { return _blocks.back(); }

    void clear() { _blocks.clear(); }
  };

  class TraceBuilder: public Builder {
  private:
    // We perform optimizations during trace generation
    
    struct GroupState {
      Value* base = nullptr;
      std::map<uint64_t, Value*> stores;

      GroupState() {}

      Value* load(Value* _base, uint64_t offset, Type type) {
        if (_base == base &&
            _base != nullptr &&
            base != nullptr &&
            stores.find(offset) != stores.end() &&
            stores.at(offset)->type() == type) {
          return stores.at(offset);
        }
        return nullptr;
      }

      void store(Value* _base, uint64_t offset, Value* value) {
        if (_base == nullptr || Interval(offset, value->type()).wraps()) {
          base = nullptr;
          stores.clear();
          return;
        }

        if (base != _base) {
          base = _base;
          stores.clear();
        }
        auto next = stores.lower_bound(offset);
        if (next != stores.begin()) {
          auto previous = std::prev(next);
          if (offset - previous->first < type_size(previous->second->type())) {
            stores.erase(previous);
          }
        }
        while (next != stores.end() && next->first - offset < type_size(value->type())) {
          next = stores.erase(next);
        }
        stores.emplace_hint(next, offset, value);
      }

      void forget(Value* _base, uint64_t offset, Type type) {
        if (_base == nullptr || base != _base || Interval(offset, type).wraps()) {
          base = nullptr;
          stores.clear();
          return;
        }
        auto next = stores.lower_bound(offset);
        if (next != stores.begin()) {
          auto previous = std::prev(next);
          if (offset - previous->first < type_size(previous->second->type())) {
            stores.erase(previous);
          }
        }
        while (next != stores.end() && next->first - offset < type_size(type)) {
          next = stores.erase(next);
        }
      }
    };
    
    static constexpr size_t MAX_POSITIVE_GROUP_LOADS = 32;
    std::unordered_map<AliasingGroup, std::unordered_set<LoadInst*>> _valid_loads;
    ExpandingVector<LoadInst*> _exact_loads;

    std::unordered_map<AliasingGroup, GroupState> _memory;
    ExpandingVector<Value*> _exact_memory;

    std::unordered_map<const AllocaInst*, AllocaInst*> _shared_allocas;
    
    Block* _guard_success = nullptr;
    Block* _reusable_guard_failure = nullptr;
    Block* _reusable_guard_success = nullptr;

    bool could_alias(LoadInst* load, Value* ptr, Type type, AliasingGroup aliasing, uint64_t offset) {
      if (load->aliasing() != aliasing) {
        return false;
      }

      if (aliasing < 0) {
        return true; // Exact aliasing
      }

      if (load->ptr() != ptr) {
        return true;
      }

      Interval load_interval(load->offset(), load->type());
      Interval store_interval(offset, type);

      return load_interval.intersects(store_interval);
    }

    Chain* _chain = nullptr;

    Value* exact_value(AliasingGroup aliasing, Type type) {
      if (Value* value = _exact_memory[-aliasing]; value && value->type() == type) {
        return value;
      }
      if (LoadInst* load = _exact_loads[-aliasing]; load && load->type() == type) {
        return load;
      }
      return nullptr;
    }

    void invalidate_memory_state() {
      _valid_loads.clear();
      _memory.clear();

      for (LoadInst*& load : _exact_loads) {
        load = nullptr;
      }

      for (Value*& value : _exact_memory) {
        value = nullptr;
      }
    }

    void invalidate_memory_for_write(AliasingGroup aliasing) {
      if (aliasing == 0) {
        invalidate_memory_state();
      } else {
        _valid_loads.erase(0);
        _memory.erase(0);
      }
    }

    void invalidate_memory_for_unknown_write(AliasingGroup aliasing) {
      invalidate_memory_for_write(aliasing);
      if (aliasing > 0) {
        _valid_loads.erase(aliasing);
        _memory.erase(aliasing);
      } else if (aliasing < 0) {
        size_t index = -static_cast<int64_t>(aliasing);
        if (index < _exact_loads.real_size()) {
          _exact_loads[index] = nullptr;
        }
        if (index < _exact_memory.real_size()) {
          _exact_memory[index] = nullptr;
        }
      }
    }
  public:
    using Builder::Builder;
    using Builder::build_call;

    Chain* chain() { return _chain; }
    void set_chain(Chain* chain) { _chain = chain; }

    AllocaInst* build_shared_alloca(const AllocaInst* key, uint64_t size, uint32_t align) {
      AllocaInst*& shared = _shared_allocas[key];
      if (!shared) {
        Block* saved_block = block();
        Inst* saved_before = before();
        move_to_begin(section()->entry());
        shared = build_alloca(size, align);
        move_to(saved_block, saved_before);
      }
      return shared;
    }

    // Use folding versions so that we get short-circuit behavior and simplifications

    Value* build_add(Value* a, Value* b) {
      return Builder::fold_add(a, b);
    }

    Value* build_sub(Value* a, Value* b) {
      return Builder::fold_sub(a, b);
    }

    Value* build_mul(Value* a, Value* b) {
      return Builder::fold_mul(a, b);
    }

    Value* build_mul_high_u(Value* a, Value* b) {
      return Builder::fold_mul_high_u(a, b);
    }

    Value* build_div_s(Value* a, Value* b) {
      return Builder::fold_div_s(a, b);
    }

    Value* build_div_u(Value* a, Value* b) {
      return Builder::fold_div_u(a, b);
    }

    Value* build_mod_s(Value* a, Value* b) {
      return Builder::fold_mod_s(a, b);
    }

    Value* build_mod_u(Value* a, Value* b) {
      return Builder::fold_mod_u(a, b);
    }

    Value* build_popcount(Value* a) {
      return Builder::fold_popcount(a);
    }

    Value* build_clz(Value* a) {
      return Builder::fold_clz(a);
    }

    Value* build_bit_reverse(Value* a) {
      return Builder::fold_bit_reverse(a);
    }

    Value* build_select(Value* cond, Value* true_value, Value* false_value) {
      return Builder::fold_select(cond, true_value, false_value);
    }

    Value* build_and(Value* a, Value* b) {
      return Builder::fold_and(a, b);
    }

    Value* build_or(Value* a, Value* b) {
      return Builder::fold_or(a, b);
    }

    Value* build_xor(Value* a, Value* b) {
      return Builder::fold_xor(a, b);
    }

    Value* build_add_ptr(Value* ptr, Value* offset) {
      return Builder::fold_add_ptr(ptr, offset);
    }

    Value* build_eq(Value* a, Value* b) {
      return Builder::fold_eq(a, b);
    }

    Value* build_lt_s(Value* a, Value* b) {
      return Builder::fold_lt_s(a, b);
    }

    Value* build_lt_u(Value* a, Value* b) {
      return Builder::fold_lt_u(a, b);
    }

    Value* build_resize_u(Value* a, Type type) {
      return Builder::fold_resize_u(a, type);
    }

    Value* build_resize_s(Value* a, Type type) {
      return Builder::fold_resize_s(a, type);
    }

    Value* build_resize_x(Value* a, Type type) {
      return Builder::fold_resize_x(a, type);
    }

    Value* build_bit_cast(Value* a, Type type) {
      return Builder::fold_bit_cast(a, type);
    }

    Value* build_shl(Value* a, Value* b) {
      return Builder::fold_shl(a, b);
    }

    Value* build_shr_u(Value* a, Value* b) {
      return Builder::fold_shr_u(a, b);
    }

    Value* build_rot_l(Value* a, Value* b) {
      return Builder::fold_rot_l(a, b);
    }

    Value* build_rot_r(Value* a, Value* b) {
      return Builder::fold_rot_r(a, b);
    }

    Value* build_shr_s(Value* a, Value* b) {
      return Builder::fold_shr_s(a, b);
    }

    // We override load/store to do simple load/store forwarding

    Value* build_load(Value* ptr, Type type, LoadFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (_guard_success || flags.has(LoadFlags::Volatile)) {
        return Builder::build_load(ptr, type, flags, aliasing, offset);
      }

      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      if (aliasing < 0) {
        if (Value* value = exact_value(aliasing, type)) {
          return value;
        }

        LoadInst* load = Builder::build_load(ptr, type, flags, aliasing, offset);
        _exact_loads[-aliasing] = load;
        _exact_memory[-aliasing] = load;
        return load;
      } else {
        if (Value* value = _memory[aliasing].load(ptr, offset, type)) {
          return value;
        }

        auto& valid_loads = _valid_loads[aliasing];
        if (aliasing > 0) {
          for (LoadInst* load : valid_loads) {
            if (load->ptr() == ptr && load->offset() == offset &&
                load->type() == type && load->flags() == flags) {
              return load;
            }
          }
        }
        LoadInst* load = Builder::build_load(ptr, type, flags, aliasing, offset);
        if (aliasing == 0 || valid_loads.size() < MAX_POSITIVE_GROUP_LOADS) {
          valid_loads.insert(load);
        }
        return load;
      }
    }

    Value* build_store(Value* ptr, Value* value, AliasingGroup aliasing, uint64_t offset) {
      return build_store(ptr, value, StoreFlags::None, aliasing, offset);
    }

    Value* build_store(Value* ptr, Value* value, StoreFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (_guard_success) {
        return Builder::build_store(ptr, value, flags, aliasing, offset);
      }

      if (flags.has(StoreFlags::Volatile)) {
        invalidate_memory_state();
        return Builder::build_store(ptr, value, flags, aliasing, offset);
      }

      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      if (aliasing < 0) {
        if (is_always_equal(_exact_memory[-aliasing], value)) {
          return nullptr;
        }
        invalidate_memory_for_write(aliasing);
        _exact_memory[-aliasing] = value;
        _exact_loads[-aliasing] = nullptr;
        return Builder::build_store(ptr, value, flags, aliasing, offset);
      } else {
        if (aliasing > 0 && is_always_equal(_memory[aliasing].load(ptr, offset, value->type()), value)) {
          return nullptr;
        }
        bool noop_store = false;
        for (auto it = _valid_loads[aliasing].begin(); it != _valid_loads[aliasing].end(); ) {
          LoadInst* load = *it;
          if (load == value && load->ptr() == ptr && load->offset() == offset) {
            noop_store = true;
            it++;
            continue;
          }
          if (could_alias(load, ptr, value->type(), aliasing, offset)) {
            it = _valid_loads[aliasing].erase(it);
          } else {
            it++;
          }
        }

        if (!noop_store) {
          invalidate_memory_for_write(aliasing);
        }
        _memory[aliasing].store(ptr, offset, value);
        if (noop_store) {
          return nullptr;
        }

        return Builder::build_store(ptr, value, flags, aliasing, offset);
      }
    }

    Value* build_cond_load(Value* ptr, Value* enable, Type type, LoadFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (_guard_success || flags.has(LoadFlags::Volatile)) {
        return Builder::fold_cond_load(ptr, enable, type, flags, aliasing, offset);
      }

      if (dynmatch(Const, enable_const, enable)) {
        if (enable_const->value()) {
          return build_load(ptr, type, flags, aliasing, offset);
        }
        return build_poison(type);
      }

      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      if (aliasing < 0) {
        if (Value* value = exact_value(aliasing, type)) {
          return value;
        }
      } else {
        if (Value* value = _memory[aliasing].load(ptr, offset, type)) {
          return value;
        }
      }

      return Builder::fold_cond_load(ptr, enable, type, flags, aliasing, offset);
    }

    Value* build_cond_store(Value* ptr, Value* value, Value* enable, StoreFlags flags, AliasingGroup aliasing, uint64_t offset) {
      if (_guard_success) {
        return Builder::fold_cond_store(ptr, value, enable, flags, aliasing, offset);
      }

      if (dynmatch(Const, enable_const, enable)) {
        if (enable_const->value()) {
          return build_store(ptr, value, flags, aliasing, offset);
        }
        return nullptr;
      }

      if (flags.has(StoreFlags::Volatile)) {
        invalidate_memory_state();
        return Builder::fold_cond_store(ptr, value, enable, flags, aliasing, offset);
      }

      if (dynmatch(AddPtrInst, add_ptr, ptr)) {
        if (dynmatch(Const, const_offset, add_ptr->offset())) {
          ptr = add_ptr->ptr();
          offset += const_offset->value();
        }
      }

      if (aliasing < 0) {
        Value* old_value = _exact_memory[-aliasing];
        if (!old_value) {
          old_value = _exact_loads[-aliasing];
        }
        if (is_always_equal(old_value, value)) {
          return nullptr;
        }
        invalidate_memory_for_write(aliasing);
        if (old_value && old_value->type() == value->type()) {
          _exact_memory[-aliasing] = fold_select(enable, value, old_value);
        } else {
          _exact_memory[-aliasing] = nullptr;
        }
        _exact_loads[-aliasing] = nullptr;
        return Builder::fold_cond_store(ptr, value, enable, flags, aliasing, offset);
      }

      if (aliasing > 0) {
        GroupState& state = _memory[aliasing];
        Value* old_value = state.load(ptr, offset, value->type());
        if (is_always_equal(old_value, value)) {
          return nullptr;
        }
        for (auto it = _valid_loads[aliasing].begin(); it != _valid_loads[aliasing].end(); ) {
          LoadInst* load = *it;
          if (could_alias(load, ptr, value->type(), aliasing, offset)) {
            it = _valid_loads[aliasing].erase(it);
          } else {
            it++;
          }
        }
        invalidate_memory_for_write(aliasing);
        if (old_value) {
          state.store(ptr, offset, fold_select(enable, value, old_value));
        } else {
          state.forget(ptr, offset, value->type());
        }
        return Builder::fold_cond_store(ptr, value, enable, flags, aliasing, offset);
      }

      invalidate_memory_for_unknown_write(aliasing);
      return Builder::fold_cond_store(ptr, value, enable, flags, aliasing, offset);
    }

    CallInst* build_call(Value* callee,
                        size_t args,
                        Type type,
                        CallConv call_conv = CallConv::Default,
                        CallFlags call_flags = CallFlags::None,
                        AliasingGroup aliasing = 0) {
      if (!_guard_success && !call_flags.has(CallFlags::Pure)) {
        invalidate_memory_for_unknown_write(aliasing);
      }
      return Builder::build_call(callee, args, type, call_conv, call_flags, aliasing);
    }

    Value* build_call(Value* callee,
                      Type type,
                      const lwir::Span<Value*>& args,
                      CallConv call_conv = CallConv::Default,
                      CallFlags call_flags = CallFlags::None,
                      AliasingGroup aliasing = 0) {
      CallInst* call = build_call(callee, args.size(), type, call_conv, call_flags, aliasing);
      for (size_t it = 0; it < args.size(); it++) {
        call->set_arg(it + 1, args[it]);
      }
      return call;
    }

    Value* build_call(Value* callee,
                      Type type,
                      const std::vector<Value*>& args,
                      CallConv call_conv = CallConv::Default,
                      CallFlags call_flags = CallFlags::None,
                      AliasingGroup aliasing = 0) {
      return build_call(callee, type, lwir::Span<Value*>((Value**) args.data(), args.size()), call_conv, call_flags, aliasing);
    }

    template <class... Args>
    Block* build_block(Args... args) {
      Block* block = Builder::build_block(args...);
      if (_chain) {
        _chain->add(block);
      }
      return block;
    }

    bool build_guard_begin(Value* value) {
      assert(value->type() == Type::Bool);
      assert(!_guard_success);

      if (dynmatch(Const, constant, value)) {
        if (constant->value()) {
          return false;
        }
      }

      bool reuse = _reusable_guard_failure && block() == _reusable_guard_success;
      if (reuse) {
        for (Inst* inst : *block()) {
          if (inst->has_side_effect() || is_lifetime_marker(inst)) {
            reuse = false;
            break;
          }
        }
      }

      Block* failure = reuse ? _reusable_guard_failure : Builder::build_block();
      _guard_success = build_block();
      fold_branch(value, _guard_success, failure);
      
      _reusable_guard_failure = failure;
      _reusable_guard_success = _guard_success;
      if (reuse) {
        section()->remove(failure);
        section()->insert_before(_guard_success, failure);
        move_to_end(_guard_success);
        _guard_success = nullptr;
        return false;
      }
      move_to_end(failure);
      return true;
    }

    void build_guard_end() {
      build_exit();

      move_to_end(_guard_success);
      _guard_success = nullptr;
    }

    void init_store(Value* ptr, Value* value, AliasingGroup aliasing, uint64_t offset) {
      invalidate_memory_for_write(aliasing);
      if (aliasing < 0) {
        _exact_memory[-aliasing] = value;
      } else {
        _valid_loads.erase(aliasing);
        _memory[aliasing].store(ptr, offset, value);
      }
    }

  };

  /* ${capi} */

  template<class K, class T, class Self>
  class BaseNameMap {
  private:
    T* _data = nullptr;
    size_t _size = 0;
  public:
    BaseNameMap() {}
    BaseNameMap(Section* section) { ((Self*)this)->init(section); }
    BaseNameMap(size_t size) { init_size(size); }

    BaseNameMap(const BaseNameMap<K, T, Self>&) = delete;
    BaseNameMap<K, T, Self>& operator=(const BaseNameMap<K, T, Self>&) = delete;

    ~BaseNameMap() { if (_data) { delete[] _data; } }

    void init_size(size_t size) {
      assert(_data == nullptr);
      _size = size;
      _data = new T[_size]();
    }

    size_t size() const { return _size; }

    void ensure_size(size_t size) {
      if (size <= _size) {
        return;
      }
      size = std::max(size, _size * 2);
      T* data = new T[size]();
      for (size_t index = 0; index < _size; index++) {
        data[index] = _data[index];
      }
      delete[] _data;
      _data = data;
      _size = size;
    }

    T& at(K* key) {
      assert(key->name() < _size);
      return _data[key->name()];
    }

    T& operator[](K* key) { return at(key); }

    const T& at(K* key) const {
      assert(key->name() < _size);
      return _data[key->name()];
    }

    const T& operator[](K* key) const { return at(key); }

    T& at_name(size_t name) {
      assert(name < _size);
      return _data[name];
    }

    const T& at_name(size_t name) const {
      assert(name < _size);
      return _data[name];
    }

    void fill(const T& value) {
      for (size_t i = 0; i < _size; i++) {
        _data[i] = value;
      }
    }
  };

  template <class T>
  class NameMap: public BaseNameMap<NamedValue, T, NameMap<T>> {
  public:
    using BaseNameMap<NamedValue, T, NameMap<T>>::BaseNameMap;

    void init(Section* section) {
      BaseNameMap<NamedValue, T, NameMap<T>>::init_size(section->name_count());
    }
  };

  template <class T>
  class BlockMap: public BaseNameMap<Block, T, BlockMap<T>> {
  public:
    using BaseNameMap<Block, T, BlockMap<T>>::BaseNameMap;

    void init(Section* section) {
      BaseNameMap<Block, T, BlockMap<T>>::init_size(section->block_count());
    }
  };

  Value* resolve_substitution(Value* value, NameMap<Value*>& substs) {
    Value* replacement = value;
    size_t steps = 0;
    while (replacement->is_named() && ((NamedValue*) replacement)->name() < substs.size()) {
      Value* next = substs[(NamedValue*) replacement];
      if (!next) {
        break;
      }
      replacement = next;
      steps++;
      assert(steps <= substs.size() && "Cycle in substitutions");
    }
    while (value != replacement) {
      Value*& next = substs[(NamedValue*) value];
      Value* old_next = next;
      next = replacement;
      value = old_next;
    }
    return replacement;
  }

  void Inst::substitute_args_iterated(NameMap<Value*>& substs) {
    for (size_t index = 0; index < arg_count(); index++) {
      set_arg(index, resolve_substitution(arg(index), substs));
    }
  }

  Value* resolve_substitution(Value* value, std::map<Value*, Value*>& substs) {
    Value* replacement = value;
    size_t steps = 0;
    while (substs.find(replacement) != substs.end()) {
      replacement = substs.at(replacement);
      steps++;
      assert(steps <= substs.size() && "Cycle in substitutions");
    }
    while (value != replacement) {
      Value* next = substs.at(value);
      substs.at(value) = replacement;
      value = next;
    }
    return replacement;
  }

  void Inst::substitute_args_iterated(std::map<Value*, Value*>& substs) {
    for (size_t index = 0; index < arg_count(); index++) {
      set_arg(index, resolve_substitution(arg(index), substs));
    }
  }

  void Inst::substitute_args(NameMap<Value*>& substs) {
    for (size_t it = 0; it < arg_count(); it++) {
      Value* argument = arg(it);
      if (argument->is_inst() && ((Inst*) argument)->name() < substs.size()) {
        if (substs[(Inst*) argument]) {
          set_arg(it, substs[(Inst*) argument]);
        }
      }
    }
  }

  void Inst::substitute_blocks(BlockMap<Block*>& substs) {
    if (dynmatch(JumpInst, jump, this)) {
      if (Block* block = substs[jump->block()]) {
        jump->set_block(block);
      }
    } else if (dynmatch(BranchInst, branch, this)) {
      if (Block* block = substs[branch->true_block()]) {
        branch->set_true_block(block);
      }
      if (Block* block = substs[branch->false_block()]) {
        branch->set_false_block(block);
      }
    }
  }

  void Inst::substitute_blocks(const std::map<Block*, Block*>& substs) {
    if (dynmatch(JumpInst, jump, this)) {
      auto it = substs.find(jump->block());
      if (it != substs.end()) {
        jump->set_block(it->second);
      }
    } else if (dynmatch(BranchInst, branch, this)) {
      auto true_it = substs.find(branch->true_block());
      if (true_it != substs.end()) {
        branch->set_true_block(true_it->second);
      }
      auto false_it = substs.find(branch->false_block());
      if (false_it != substs.end()) {
        branch->set_false_block(false_it->second);
      }
    }
  }

  template<class BuilderType = Builder>
  class SectionReader {
  private:
    BuilderType _builder;
    std::istream& _stream;
    int lineno = 1;
    int columno = 0;

    std::unordered_map<std::string, Block*> _block_labels;
    std::unordered_set<std::string> _seen_block_definitions;
    std::unordered_map<std::string, Value*> _value_labels;

    char get_char() {
      char c = _stream.get();
      if (c == '\n') {
        lineno++;
        columno = 0;
      } else {
        columno++;
      }
      return c;
    }

    void skip_whitespace() {
      while (std::isspace(_stream.peek())) {
        get_char();
      }
    }

    std::string get_word() {
      std::string word;
      char c;
      skip_whitespace();
      while (true) {
        c = _stream.peek();
        if (c == EOF) {
          return word;
        }
        if (!std::isalnum(c) && c != '_' && c != '.' && c != '%') {
          break;
        }
        word += get_char();
      }
      if (word.empty()) {
        error("Expected a word");
      }
      skip_whitespace();
      return word;
    }

    void expect_char(char expected) {
      skip_whitespace();
      char c = get_char();
      if (c != expected) {
        error(std::string("Expected '") + expected + "'" + ", got '" + c + "'");
      }
    }

    void expect_word(std::string expected) {
      skip_whitespace();
      std::string word = get_word();
      skip_whitespace();
      if (word != expected) {
        error(std::string("Expected \"") + expected + "\"" + ", got \"" + word + "\"");
      }
    }

    [[noreturn]] void error(const std::string& message) {
      throw_error(std::runtime_error, "Error reading section: " << message << " at line " << lineno << ", column " << columno);
    }

    Type read_type() {
      std::string type_name = get_word();
      if (type_name == "Void") {
        return Type::Void;
      } else if (type_name == "Int8") {
        return Type::Int8;
      } else if (type_name == "Int16") {
        return Type::Int16;
      } else if (type_name == "Int32") {
        return Type::Int32;
      } else if (type_name == "Int64") {
        return Type::Int64;
      } else if (type_name == "Float32") {
        return Type::Float32;
      } else if (type_name == "Float64") {
        return Type::Float64;
      } else if (type_name == "Bool") {
        return Type::Bool;
      } else if (type_name == "Ptr") {
        return Type::Ptr;
      } else {
        error("Unknown type '" + type_name + "'");
      }
    }

    CallConv read_call_conv() {
      std::string call_conv_name = get_word();
      if (call_conv_name == "Default") {
        return CallConv::Default;
      } else if (call_conv_name == "PreserveNone") {
        return CallConv::PreserveNone;
      } else {
        error("Unknown calling convention '" + call_conv_name + "'");
      }
    }

    MetadataKind read_metadata_kind() {
      std::string name = get_word();
      if (name == "LifetimeStart") {
        return MetadataKind::LifetimeStart;
      } else if (name == "LifetimeEnd") {
        return MetadataKind::LifetimeEnd;
      } else if (name == "LoopBound") {
        return MetadataKind::LoopBound;
      } else {
        error("Unknown metadata kind '" + name + "'");
      }
    }

    int32_t read_int32() {
      skip_whitespace();
      std::string int_str;
      if (_stream.peek() == '-') {
        int_str += get_char();
      }
      int_str += get_word();
      int32_t value;
      const char* end = int_str.data() + int_str.size();
      std::from_chars_result result = std::from_chars(int_str.data(), end, value);
      if (result.ec == std::errc() && result.ptr == end) {
        return value;
      }
      error("Invalid integer literal '" + int_str + "'");
    }

    uint64_t read_uint64() {
      std::string int_str = get_word();
      uint64_t value;
      const char* end = int_str.data() + int_str.size();
      std::from_chars_result result = std::from_chars(int_str.data(), end, value);
      if (result.ec != std::errc() || result.ptr != end) {
        error("Invalid integer literal '" + int_str + "'");
      }
      return value;
    }

    Block* read_block_argument() {
      std::string block_name = get_word();
      if (_block_labels.count(block_name) == 0) {
        // create a forward reference to the block
        _block_labels[block_name] = _builder.build_block();
      }
      return _block_labels[block_name];
    }

    Value* read_value_arg() {
      char c = _stream.peek();
      if (c == '%') {
        std::string value_name = get_word();
        if (_value_labels.count(value_name) == 0) {
          error("Undefined value '" + value_name + "'");
        }
        return _value_labels[value_name];
      } else if (c == '@') {
        get_char(); // consume '@'
        std::string sym_name = get_word();
        expect_char(':');
        if (sym_name == "intrinsic" && _stream.peek() == ':') {
          get_char();
          std::string name = get_word();
          if (name == "memset") {
            return Intrinsic::memset;
          } else if (name == "memcpy") {
            return Intrinsic::memcpy;
          } else if (name == "write_closure") {
            return Intrinsic::write_closure;
          }
          error("Unknown intrinsic '" + name + "'");
        }
        Type type = read_type();
        return _builder.build_symbol(type, sym_name);
      } else {
        return read_const();
      }
    }

    std::vector<Value*> read_value_arg_list() {
      std::vector<Value*> args;
      // read comma separated list of value args
      while (true) {
        skip_whitespace();
        char c = _stream.peek();
        if (c != '%' && c != '@' && !std::isdigit(c)) {
          break;
        }
        args.push_back(read_value_arg());
        skip_whitespace();
        // it can either be a comma or the end of the line
        if (_stream.peek() == ',') {
          get_char();
          continue;
        }
        break;
      }
      return args;
    }

    Value* read_const() {
      uint64_t value = read_uint64();
      expect_char(':');
      Type type = read_type();
      return _builder.build_const(type, value);
    }

    template<typename FlagsType>
    FlagsType read_flags() {
      expect_char('{');

      uint32_t flags_bits = 0;

      skip_whitespace();
      if (_stream.peek() == '}') {
        get_char();
        return FlagsType(flags_bits);
      }

      // Parse flags
      while (true) {
        std::string flag_name = get_word();

        // Linear search through FlagsType::NAMES
        bool found = false;
        for (size_t i = 0; i < FlagsType::COUNT; i++) {
          if (flag_name == FlagsType::NAMES[i]) {
            flags_bits |= (1 << i);
            found = true;
            break;
          }
        }

        if (!found) {
          error("Unknown flag '" + flag_name + "'");
        }
        skip_whitespace();
        if (_stream.peek() == ',') {
          get_char();
        } else {
          expect_char('}');
          break;
        }
      }
      return FlagsType(flags_bits);
    }

/* ${read_opcode} */

  public:
    SectionReader(Section* section, std::istream& stream): _builder(section), _stream(stream) {
      std::string word = get_word();
      if (word != "section") {
        error("Expected 'section'");
      }
      skip_whitespace();
      expect_char('{');
      while (true) {
        skip_whitespace();
        if (_stream.eof()) {
          error("Unexpected end of file");
        }
        if (_stream.peek() == '}') {
          get_char();
          break;
        }
        read_block();
      }
    }

    static Section* read_section(Context& context, Allocator& allocator, std::istream& stream) {
      Section* section = new Section(context, allocator);
      SectionReader<BuilderType> reader(section, stream);
      return section;
    }

    void read_block() {
      // syntax: b0(%0: Ptr):
      std::string block_name = get_word();
      // read arguments
      std::vector<Type> arg_types;
      std::vector<std::string> arg_names;
      if (_stream.peek() == '(') {
        expect_char('(');
        while (true) {
          std::string arg_name = get_word();
          arg_names.push_back(arg_name);
          expect_char(':');
          Type arg_type = read_type();
          arg_types.push_back(arg_type);
          if (_stream.peek() == ',') {
            get_char();
          } else {
            expect_char(')');
            break;
          }
        }
      }
      expect_char(':');
      // create or get block. it might already be created if
      // there was a forward reference to it, but it shouldn't
      // be defined yet
      if (_seen_block_definitions.count(block_name)) {
        error("Block '" + block_name + "' is already defined");
      }
      _seen_block_definitions.insert(block_name);
      Block* block;
      if (_block_labels.count(block_name)) {
        block = _block_labels[block_name];
        // create arguments
        std::vector<Arg*> args;
        for (size_t i = 0; i < arg_types.size(); i++) {
          args.push_back(_builder.alloc_arg(arg_types[i], i));
        }
        block->set_args(_builder.alloc_span(args));
      } else {
        block = _builder.build_block(arg_types);
        _block_labels[block_name] = block;
      }
      for (size_t i = 0; i < arg_types.size(); i++) {
        _value_labels[arg_names[i]] = block->arg(i);
      }
      _builder.move_to_end(block);

      // read instructions until we reach a terminator
      while (true) {
        skip_whitespace();
        std::string value_name;
        if (_stream.peek() == '%') {
          value_name = get_word();
          expect_char('=');
        } else {
          value_name = "";
        }
        std::string opcode = get_word();
        Value* value = read_opcode(opcode);
        if (!value_name.empty()) {
          _value_labels[value_name] = value;
          if (dynmatch(Inst, inst, value)) {
            if (inst->has_side_effect() && inst->type() == Type::Void) {
              error("Instructions with side effects and no return value cannot be named");
            }
          }
        } else {
          if (dynmatch(Inst, inst, value)) {
            if (!inst->has_side_effect() && !inst->is_terminator() &&
                !dynamic_cast<CommentInst*>(inst) && !dynamic_cast<MetadataInst*>(inst)) {
              error("Instructions without side effects must be named");
            }
            if (inst->has_side_effect() && inst->type() != Type::Void) {
              error("Instructions with side effects and a return value must be named");
            }
          }
        }
        if (dynmatch(Inst, inst, value)) {
          if (inst->is_terminator()) {
            break;
          }
        }
      }
    }
  };

  template <class Self>
  class Pass {
  private:
  public:
    Pass(Section* section) {
      section->autoname();
    }

    ~Pass() {
    }

    template <class... Args>
    static void run(Args&&... args) {
      Self self(std::forward<Args>(args)...);
    }
  };

  class DeadCodeElim: public Pass<DeadCodeElim> {
  public:
    DeadCodeElim(Section* section): Pass(section) {
      NameMap<bool> used(section);
      std::vector<std::pair<Block*, MetadataInst*>> metadata;

      for (Block* block : section->rev_range()) {
        for (auto it = block->rbegin(); it != block->rend(); ) {
          Inst* inst = *it;
          if (dynmatch(MetadataInst, marker, inst)) {
            metadata.emplace_back(block, marker);
            it++;
          } else if (used[inst] ||
                     inst->has_side_effect() ||
                     inst->is_terminator() ||
                     dynamic_cast<CommentInst*>(inst)) {
            used[inst] = true;
            for (Value* arg : inst->args()) {
              if (arg->is_inst()) {
                used[(Inst*) arg] = true;
              }
            }
            it++;
          } else {
            it = it.erase();
          }
        }
      }

      for (auto [block, marker] : metadata) {
        for (Value* arg : marker->args()) {
          if (dynmatch(Inst, inst, arg); inst && !used[inst]) {
            block->remove(marker);
            break;
          }
        }
      }
    }
  };

  inline std::unordered_set<AliasingGroup> find_aliasing(const std::set<Block*>& blocks) {
    std::unordered_set<AliasingGroup> groups;
    for (Block* block : blocks) {
      for (Inst* inst : *block) {
        if (std::optional<AliasingGroup> group = inst->maybe_aliasing()) {
          groups.insert(*group);
        }
      }
    }
    return groups;
  }

  inline bool could_alias(AliasingGroup a, AliasingGroup b) {
    return a == 0 || b == 0 || a == b;
  }

  inline bool could_alias(AliasingGroup group, const std::unordered_set<AliasingGroup>& groups) {
    return !groups.empty() && (group == 0 || groups.count(0) || groups.count(group));
  }

  template <class LoadT>
  inline bool could_alias(LoadT* load, StoreInst* store) {
    if (!could_alias(load->aliasing(), store->aliasing())) {
      return false;
    }

    if (load->aliasing() == 0 || store->aliasing() == 0) {
      return true;
    }

    if (load->aliasing() < 0) {
      return true; // Exact aliasing
    }

    if (load->ptr() != store->ptr()) {
      return true;
    }

    Interval load_interval(load->offset(), load->type());
    Interval store_interval(store->offset(), store->value()->type());

    return load_interval.intersects(store_interval);
  }

  class AllocaAliasing: public Pass<AllocaAliasing> {
  private:
    struct AllocaInfo {
      bool eligible = true;
      std::optional<AliasingGroup> existing_group;
      std::vector<Inst*> accesses;

      void make_ineligible() {
        if (eligible) {
          eligible = false;
          existing_group = std::nullopt;
          accesses.clear();
        }
      }
    };

    std::unordered_map<AllocaInst*, AllocaInfo> _alloca_info;
    std::unordered_map<AliasingGroup, std::optional<AllocaInst*>> _confined; // ensure idempotency of the pass
    NameMap<AllocaInst*> _prov;
    AliasingGroup _max_group = 0;

    AllocaInst* prov_at(Value* ptr) {
      if (ptr->is_named()) {
        NamedValue* named_ptr = (NamedValue*) ptr;
        if (_prov[named_ptr]) {
          return _prov[named_ptr];
        }
      }
      return nullptr;
    }

    void access(Inst* access, Value* ptr, AliasingGroup aliasing) {
      if (aliasing > _max_group) {
        _max_group = aliasing;
      }
      if (AllocaInst* prov = prov_at(ptr)) {
        AllocaInfo& info = _alloca_info[prov];
        if (info.eligible) {
          info.accesses.push_back(access);
          if (aliasing < 0) {
            info.make_ineligible();
          } else if (info.existing_group) {
            if (aliasing != *info.existing_group) {
              info.make_ineligible();
            }
          } else {
            info.existing_group = aliasing;
          }
        }

        if (_confined.find(aliasing) == _confined.end()) {
          _confined[aliasing] = prov;
        } else if (_confined[aliasing] != prov) {
          _confined[aliasing] = std::nullopt;
        }
      } else {
        _confined[aliasing] = std::nullopt;
      }
    }

    void escape(Value* value) {
      if (AllocaInst* prov = prov_at(value)) {
        _alloca_info[prov].make_ineligible();
      }
    }
  public:
    AllocaAliasing(Section* section): Pass(section), _prov(section) {
      assert(section->ordering() >= BlockOrdering::Dominator);
      for (Block* block : *section) {
        for (Inst* inst : *block) {
          if (dynmatch(AllocaInst, alloca, inst)) {
            _alloca_info[alloca] = AllocaInfo();
            _prov[alloca] = alloca;
          } else if (dynmatch(StoreInst, store, inst)) {
            access(store, store->ptr(), store->aliasing());
            escape(store->value());
          } else if (dynmatch(LoadInst, load, inst)) {
            access(load, load->ptr(), load->aliasing());
          } else if (dynmatch(CondStoreInst, store, inst)) {
            access(store, store->ptr(), store->aliasing());
            escape(store->value());
          } else if (dynmatch(CondLoadInst, load, inst)) {
            access(load, load->ptr(), load->aliasing());
          } else if (dynmatch(AddPtrInst, add_ptr, inst)) {
            if (prov_at(add_ptr->arg(0))) {
              _prov[add_ptr] = prov_at(add_ptr->arg(0));
            }
            escape(add_ptr->arg(1));
          } else if (dynmatch(CallInst, call, inst)) {
            if (call->callee() == Intrinsic::memset) {
              access(call, call->arg(1), call->aliasing());
              escape(call->arg(2));
              escape(call->arg(3));
            } else {
              _max_group = std::max(_max_group, call->aliasing());
              if (call->aliasing() == 0 && call->flags().has(CallFlags::NoEscape)) {
                escape(call->callee());
              } else {
                for (Value* arg : call->args()) {
                  escape(arg);
                }
              }
            }
          } else if (!dynamic_cast<MetadataInst*>(inst)) {
            for (Value* arg : inst->args()) {
              escape(arg);
            }
          }
        }
      }

      for (auto& [alloca, info] : _alloca_info) {
        if (info.eligible && info.existing_group &&
            (*info.existing_group == 0 || !_confined.at(*info.existing_group))) {
          if (_max_group == INT32_MAX) {
            break;
          }
          AliasingGroup group = ++_max_group;
          for (Inst* access : info.accesses) {
            if (dynmatch(StoreInst, store, access)) {
              store->set_aliasing(group);
            } else if (dynmatch(LoadInst, load, access)) {
              load->set_aliasing(group);
            } else if (dynmatch(CondStoreInst, store, access)) {
              store->set_aliasing(group);
            } else if (dynmatch(CondLoadInst, load, access)) {
              load->set_aliasing(group);
            } else if (dynmatch(CallInst, call, access)) {
              call->set_aliasing(group);
            }
          }
        }
      }
    }
  };

  class RefineAliasing: public Pass<RefineAliasing> {
  private:
    struct GroupInfo {
      bool is_invalid = false;
      Value* base = nullptr;
      Type type = Type::Void;
    };

    struct Key {
      AliasingGroup group;
      uint64_t offset;

      Key(AliasingGroup _group, uint64_t _offset):
        group(_group), offset(_offset) {}

      bool operator==(const Key& other) const {
        return group == other.group && offset == other.offset;
      }
    };

    struct KeyHash {
      size_t operator()(const Key& key) const {
        return lwir::hash_16_bytes(static_cast<uint64_t>(key.group), key.offset);
      }
    };

    ExpandingVector<GroupInfo> _groups;
    AliasingGroup _min_exact_group = 0;
    std::vector<LoadInst*> _loads;
    std::vector<StoreInst*> _stores;
    std::unordered_map<Key, AliasingGroup, KeyHash> _exact_groups;
    Value* _only_base;

    void access(AliasingGroup aliasing, Value* ptr, uint64_t offset, Type type) {
      assert(aliasing > 0);
      GroupInfo& group = _groups[aliasing];
      if (!group.is_invalid) {
        if (group.base == nullptr) {
          group.base = ptr;
          group.type = type;
        }
        if ((_only_base && ptr != _only_base) ||
            group.base != ptr || group.type != type || offset % type_size(type) != 0) {
          group.is_invalid = true;
        }
      }
    }

    void invalidate(AliasingGroup aliasing) {
      if (aliasing > 0) {
        _groups[aliasing].is_invalid = true;
      } else {
        _min_exact_group = std::min(_min_exact_group, aliasing);
      }
    }

    AliasingGroup apply(AliasingGroup aliasing, uint64_t offset) {
      assert(aliasing > 0);
      if (_groups[aliasing].is_invalid) {
        return aliasing;
      }

      Key key(aliasing, offset);
      if (_exact_groups.find(key) == _exact_groups.end()) {
        _exact_groups[key] = --_min_exact_group;
      }
      return _exact_groups[key];
    }
  public:
    RefineAliasing(Section* section, Value* only_base = nullptr): Pass(section), _only_base(only_base) {
      assert(!_only_base || _only_base->type() == Type::Ptr);
      for (Block* block : *section) {
        for (Inst* inst : *block) {
          if (dynmatch(LoadInst, load, inst)) {
            if (load->aliasing() > 0) {
              _loads.push_back(load);
              access(load->aliasing(), load->ptr(), load->offset(), inst->type());
            } else {
              _min_exact_group = std::min(_min_exact_group, load->aliasing());
            }
          } else if (dynmatch(StoreInst, store, inst)) {
            if (store->aliasing() > 0) {
              _stores.push_back(store);
              access(store->aliasing(), store->ptr(), store->offset(), store->value()->type());
            } else {
              _min_exact_group = std::min(_min_exact_group, store->aliasing());
            }
          } else if (auto group = inst->maybe_aliasing()) {
            invalidate(*group);
          }
        }
      }

      if (static_cast<int64_t>(_min_exact_group) + INT32_MAX <
          static_cast<int64_t>(_loads.size() + _stores.size())) {
        return;
      }

      for (LoadInst* load : _loads) {
        load->set_aliasing(apply(load->aliasing(), load->offset()));
      }

      for (StoreInst* store : _stores) {
        store->set_aliasing(apply(store->aliasing(), store->offset()));
      }
    }
  };

  class DeadStoreElim: public Pass<DeadStoreElim> {
  private:
    NameMap<bool> _unused;
    ExpandingVector<StoreInst*> _last_store;
    std::unordered_map<AliasingGroup, std::vector<StoreInst*>> _overwrite_candidates;
    std::unordered_map<AliasingGroup, std::vector<CondStoreInst*>> _cond_candidates;

    void release_cond_candidates(AliasingGroup aliasing) {
      auto it = _cond_candidates.find(aliasing);
      if (it == _cond_candidates.end()) return;
      for (CondStoreInst* store : it->second) {
        _unused[store] = false;
      }
      _cond_candidates.erase(it);
    }

    void release_all_cond_candidates() {
      for (auto& [aliasing, stores] : _cond_candidates) {
        for (CondStoreInst* store : stores) {
          _unused[store] = false;
        }
      }
      _cond_candidates.clear();
    }

    static bool same_store_location(StoreInst* a, StoreInst* b) {
      return a->ptr() == b->ptr() &&
             a->offset() == b->offset() &&
             a->value()->type() == b->value()->type();
    }

    void record_overwrite(StoreInst* store) {
      auto& candidates = _overwrite_candidates[store->aliasing()];
      for (StoreInst*& earlier : candidates) {
        if (same_store_location(earlier, store)) {
          _unused[earlier] = true;
          earlier = store;
          return;
        }
      }
      candidates.push_back(store);
    }

    template <class LoadT>
    void forget_possibly_read_stores(LoadT* load) {
      if (_overwrite_candidates.find(load->aliasing()) == _overwrite_candidates.end()) return;
      auto& candidates = _overwrite_candidates.at(load->aliasing());
      auto removed = std::remove_if(candidates.begin(), candidates.end(), [load](StoreInst* store) {
        return could_alias(load, store);
      });
      candidates.erase(removed, candidates.end());
    }

    void mark_stores_live() {
      _overwrite_candidates.clear();
      release_all_cond_candidates();
      for (StoreInst*& store : _last_store) {
        if (store) {
          _unused[store] = false;
          store = nullptr;
        }
      }
    }
  public:
    DeadStoreElim(Section* section): Pass(section), _unused(section) {
      for (Block* block : *section) {
        for (Inst* inst : *block) {
          if (dynmatch(StoreInst, store, inst)) {
            if (store->aliasing() < 0) {
              _last_store[-store->aliasing()] = store;
              _unused[store] = true;
              _cond_candidates.erase(store->aliasing());
            } else if (store->aliasing() > 0) {
              record_overwrite(store);
            }
          } else if (dynmatch(CondStoreInst, cond_store, inst)) {
            if (cond_store->aliasing() < 0 && !cond_store->is_volatile()) {
              _unused[cond_store] = true;
              _cond_candidates[cond_store->aliasing()].push_back(cond_store);
            }
          } else if (dynmatch(LoadInst, load, inst)) {
            if (load->aliasing() < 0) {
              StoreInst* store = _last_store[-load->aliasing()];
              if (store) {
                _unused[store] = false;
              }
              release_cond_candidates(load->aliasing());
            } else if (load->aliasing() == 0) {
              mark_stores_live();
            } else {
              forget_possibly_read_stores(load);
            }
          } else if (dynmatch(CondLoadInst, cond_load, inst)) {
            if (cond_load->aliasing() < 0) {
              StoreInst* store = _last_store[-cond_load->aliasing()];
              if (store) {
                _unused[store] = false;
              }
              release_cond_candidates(cond_load->aliasing());
            } else if (cond_load->aliasing() == 0) {
              mark_stores_live();
            } else {
              forget_possibly_read_stores(cond_load);
            }
          } else if (dynamic_cast<CallInst*>(inst) && inst->has_side_effect()) {
            mark_stores_live();
          }
        }

        mark_stores_live();

        block->filter_inplace([&](Inst* inst) {
          return !_unused[inst] || inst->is_volatile();
        });
      }
    }
  };

  class KnownBits {
  public:
    struct Bits {
      Type type = Type::Void;
      uint64_t mask = 0;
      uint64_t value = 0;
      
      Bits() {}
      Bits(Type _type, uint64_t _mask, uint64_t _value):
        type(_type),
        mask(_mask & type_mask(_type)),
        value(_value & type_mask(_type) & _mask) {
        assert ((value & ~mask) == 0);
      }

      static uint64_t mask_through_highest_bit(uint64_t value) {
        return value ? ~uint64_t(0) >> __builtin_clzll(value) : 0;
      }

      static Bits unsigned_range(Type type, uint64_t minimum, uint64_t maximum) {
        assert(minimum <= maximum);
        assert((maximum & ~type_mask(type)) == 0);
        return Bits(type, ~mask_through_highest_bit(minimum ^ maximum), minimum);
      }

      static Bits unsigned_upper_bound(Type type, uint64_t bound) {
        return unsigned_range(type, 0, bound);
      }

      static Bits unsigned_lower_bound(Type type, uint64_t bound) {
        return unsigned_range(type, bound, type_mask(type));
      }

      uint64_t umin() const {
        return value;
      }

      Bits popcount() const {
        return unsigned_range(type, __builtin_popcountll(umin()), __builtin_popcountll(umax()));
      }

      uint64_t umax() const {
        return value | (~mask & type_mask(type));
      }

      static Bits constant(Type type, uint64_t value) {
        return Bits(type, type_mask(type), value);
      }

      static Bits constant(bool value) {
        return Bits::constant(Type::Bool, value ? 1 : 0);
      }

      static Bits constant(void* ptr) {
        return Bits::constant(Type::Ptr, (uint64_t)(uintptr_t) ptr);
      }

      bool is_known(size_t bit) const {
        return (mask & (uint64_t(1) << bit)) != 0;
      }

      bool operator==(Bits other) {
        return type == other.type && mask == other.mask && value == other.value;
      }

      std::optional<bool> at(size_t bit) const {
        if (mask & (uint64_t(1) << bit)) {
          return (value & (uint64_t(1) << bit)) != 0;
        }
        return {};
      }

      bool is_const() const {
        return mask == type_mask(type);
      }

      bool matches_const(uint64_t other) const {
        return (mask & other) == (mask & value);
      }

      #define switch_type(op) \
        switch (type) { \
          case Type::Int8: res = (int8_t(a) op int8_t(b)); break; \
          case Type::Int16: res = (int16_t(a) op int16_t(b)); break; \
          case Type::Int32: res = (int32_t(a) op int32_t(b)); break; \
          case Type::Int64: res = (int64_t(a) op int64_t(b)); break; \
          default: assert(false && "Unsupported type"); \
        }

      static Bits div_u(Type type, uint64_t a, uint64_t b) {
        if (b == 0) {
          return Bits(type, 0, 0);
        }
        return Bits::constant(type, a / b);
      }

      static Bits div_s(Type type, uint64_t a, uint64_t b) {
        if (b == 0 ||
            (a == (uint64_t(1) << (type_width(type) - 1)) && b == type_mask(type))) {
          return Bits(type, 0, 0);
        }
        uint64_t res = 0;
        switch_type(/)
        return Bits::constant(type, res);
      }

      static Bits mod_u(Type type, uint64_t a, uint64_t b) {
        if (b == 0) {
          return Bits(type, 0, 0);
        }
        return Bits::constant(type, a % b);
      }

      static Bits mod_s(Type type, uint64_t a, uint64_t b) {
        if (b == 0 ||
            (a == (uint64_t(1) << (type_width(type) - 1)) && b == type_mask(type))) {
          return Bits(type, 0, 0);
        }
        uint64_t res = 0;
        switch_type(%)
        return Bits::constant(type, res);
      }

      static Bits lt_u(Type type, uint64_t a, uint64_t b) {
        return Bits::constant(a < b);
      }

      static Bits lt_s(Type type, uint64_t a, uint64_t b) {
        bool res = false;
        switch_type(<)
        return Bits::constant(res);
      }

      #undef switch_type

      #define const_binop(name, result_type, expr) \
        Bits name(const Bits& other) const { \
          if (is_const() && other.is_const()) { \
            return expr; \
          } \
          return Bits(result_type, 0, 0); \
        }
      
      const_binop(operator*, type, Bits::constant(type, value * other.value))
      const_binop(mul_high_u, type, Bits::constant(type, uint64_t((__uint128_t(value) * other.value) >> type_width(type))))

      const_binop(div_u, type, div_u(type, value, other.value))
      const_binop(div_s, type, div_s(type, value, other.value))
      const_binop(mod_s, type, mod_s(type, value, other.value))

      #undef const_binop

      Bits mod_u(const Bits& other) const {
        if (is_const() && other.is_const()) {
          return mod_u(type, value, other.value);
        }
        if (other.is_const() && other.value != 0) {
          uint64_t maximum = other.value - 1;
          if ((other.value & maximum) == 0) {
            // x %u 2^n => x & (2^n - 1)
            return *this & Bits::constant(type, maximum);
          }
          // x %u C <=u C - 1 for nonzero C
          return Bits::unsigned_upper_bound(type, maximum);
        }
        return Bits(type, 0, 0);
      }

      Bits lt_s(const Bits& other) const {
        // a <s b => (a ^ sign_bit) <u (b ^ sign_bit)
        Bits sign = Bits::constant(type, uint64_t(1) << (type_width(type) - 1));
        return (*this ^ sign).lt_u(other ^ sign);
      }

      Bits lt_u(const Bits& other) const {
        if (umax() < other.umin()) {
          return Bits::constant(true);
        }
        if (umin() >= other.umax()) {
          return Bits::constant(false);
        }
        return Bits(Type::Bool, 0, 0);
      }

      Bits eq(const Bits& other) const {
        if ((mask & other.mask & value) != (mask & other.mask & other.value)) {
          return Bits::constant(false);
        } else if (is_const() && other.is_const()) {
          return Bits::constant(value == other.value);
        }
        return Bits(Type::Bool, 0, 0);
      }

      Bits operator&(const Bits& other) const {
        return Bits(
          type,
          (mask & other.mask) | (mask & ~value) | (other.mask & ~other.value),
          value & other.value
        );
      }

      Bits operator|(const Bits& other) const {
        return Bits(
          type,
          (mask & other.mask) | (mask & value) | (other.mask & other.value),
          value | other.value
        );
      }

      Bits operator^(const Bits& other) const {
        return Bits(
          type,
          mask & other.mask,
          value ^ other.value
        );
      }

      Bits operator+(const Bits& other) const {
        // compute value and mask following the approach of "Sound, Precise, and
        // Fast Abstract Interpretation with Tristate Numbers"
        // https://arxiv.org/abs/2105.05398
        // see also https://pypy.org/posts/2024/08/toy-knownbits.html
        uint64_t sum_values = value + other.value;
        uint64_t this_unknowns = ~mask;
        uint64_t other_unknowns = ~other.mask;

        uint64_t sum_unknowns = this_unknowns + other_unknowns;
        uint64_t all_carries = sum_values + sum_unknowns;
        uint64_t ones_carries = all_carries ^ sum_values;
        uint64_t unknowns = this_unknowns | other_unknowns | ones_carries;
        Bits c = Bits(type, ~unknowns, sum_values & ~unknowns);
        return c;
      }

      Bits operator-(const Bits& other) const {
        uint64_t diff_value = value - other.value;
        uint64_t this_unknowns = ~mask;
        uint64_t other_unknowns = ~other.mask;

        uint64_t val_borrows = (diff_value + this_unknowns) ^ (diff_value - other_unknowns);
        uint64_t unknowns = this_unknowns | other_unknowns | val_borrows;
        uint64_t value = diff_value & ~unknowns;
        Bits c = Bits(type, ~unknowns, diff_value & ~unknowns);
        return c;
      }

      Bits shl(size_t shift) const {
        if (shift >= type_width(type)) {
          return Bits(type, 0, 0);
        }
        return Bits(
          type,
          ((mask << shift) | ((uint64_t(1) << shift) - 1)) & type_mask(type),
          (value << shift) & type_mask(type)
        );
      }

      Bits shr_u(size_t shift) const {
        if (shift >= type_width(type)) {
          return Bits(type, 0, 0);
        }
        return Bits(
          type,
          (mask >> shift) | (type_mask(type) & ~(type_mask(type) >> shift)),
          value >> shift
        );
      }

      Bits shr_s(size_t shift) const {
        if (shift >= type_width(type)) {
          return Bits(type, 0, 0);
        }
        Bits result(
          type,
          (mask >> shift),
          value >> shift
        );
        std::optional<bool> sign_bit = at(type_width(type) - 1);
        if (sign_bit.has_value()) {
          uint64_t upper_bits = type_mask(type) & ~(type_mask(type) >> shift);
          result.mask |= upper_bits;
          if (sign_bit.value()) {
            result.value |= upper_bits;
          } else {
            result.value &= ~upper_bits;
          }
        }
        return result;
      }

      Bits join(const Bits& other) const {
        assert(type == other.type);
        return Bits(type, mask & other.mask & ~(value ^ other.value), value);
      }

      #define shift_by_bits(name) \
        Bits name(const Bits& other) const { \
          if (other.is_const()) { \
            return name(other.value); \
          } \
          size_t width = type_width(type); \
          if (other.umin() >= width) { \
            return Bits(type, 0, 0); \
          } \
          Bits result = *this; \
          for (size_t shift = 1; shift < width; shift *= 2) { \
            if ((other.mask & shift) == 0) { \
              result = result.join(result.name(shift)); \
            } else if (other.value & shift) { \
              result = result.name(shift); \
            } \
          } \
          return result; \
        }
      
      shift_by_bits(shl)
      shift_by_bits(shr_u)
      shift_by_bits(shr_s)

      #undef shift_by_bits

      Bits resize_u(Type to) const {
        return Bits(
          to,
          (mask & type_mask(type) & type_mask(to)) | (type_mask(to) & ~type_mask(type)),
          value & type_mask(type) & type_mask(to)
        );
      }

      Bits resize_s(Type to) const {
        Bits result(
          to,
          mask & type_mask(type) & type_mask(to),
          value & type_mask(type) & type_mask(to)
        );
        std::optional<bool> sign_bit = at(type_width(type) - 1);
        if (sign_bit.has_value()) {
          uint64_t upper_bits = type_mask(to) & ~type_mask(type);
          result.mask |= upper_bits;
          if (sign_bit.value()) {
            result.value |= upper_bits;
          } else {
            result.value &= ~upper_bits;
          }
        }
        return result;
      }

      Bits resize_x(Type to) const {
        return Bits(
          to,
          mask & type_mask(type) & type_mask(to),
          value
        );
      }

      Bits select(const Bits& a, const Bits& b) const {
        if (is_const()) {
          if (value != 0) {
            return a;
          } else {
            return b;
          }
        }

        return a.join(b);
      }

      std::optional<Bits> and_backwards(const Bits& argument) const {
        // if this is the result an and-operation,
        // and other is one of the arguments,
        // what do we know about the other argument?
        // if we have a place where result is 1 but argument is 0, then we are
        // inconsistent
        if (value & argument.mask & ~argument.value) {
          return {};
        }
        // in all the places where the result is 1 both arguments have to 1. in
        // the places where the result is 0, other has to be 0 iff argument is known 1.
        uint64_t other_mask = (argument.value & mask) | value;
        return Bits(type, other_mask, value);
      }

      std::optional<Bits> or_backwards(const Bits& argument) const {
        if (mask & ~value & argument.value) {
          return {};
        }
        uint64_t other_mask = (argument.mask & ~argument.value & mask) | (mask & ~value);
        return Bits(type, other_mask, value);
      }

      std::optional<Bits> shl_backwards(size_t shift) const {
        if (shift >= type_width(type)) {
          return {};
        }
        uint64_t valid_mask = (uint64_t(1) << shift) - 1;
        if (value & valid_mask) {
          return {};
        }
        return Bits(type, mask >> shift, value >> shift);
      }

      std::optional<Bits> shr_u_backwards(size_t shift) const {
        if (shift >= type_width(type)) {
          return {};
        }
        uint64_t valid_mask = type_mask(type) >> shift;
        if (value & ~valid_mask) {
          return {};
        }
        return Bits(type, mask << shift, value << shift);
      }

      void write(std::ostream& stream) const {
        size_t bits = type == Type::Bool ? 1 : type_size(type) * 8;
        for (size_t it = bits; it-- > 0; ) {
          std::optional<bool> bit = at(it);
          if (bit.has_value()) {
            stream << (bit.value() ? '1' : '0');
          } else {
            stream << '_';
          }
        }
      }

      void store(uint8_t* ptr) {
        assert(is_const());
        switch (type_size(type)) {
          case 1: *ptr = (uint8_t) value; break;
          case 2: *(uint16_t*) ptr = (uint16_t) value; break;
          case 4: *(uint32_t*) ptr = (uint32_t) value; break;
          case 8: *(uint64_t*) ptr = (uint64_t) value; break;
          default:
            assert(false); // Unreachable
        }
      }

      static Bits load(uint8_t* ptr, Type type) {
        uint64_t value = 0;
        switch (type_size(type)) {
          case 1: value = *ptr; break;
          case 2: value = *(uint16_t*) ptr; break;
          case 4: value = *(uint32_t*) ptr; break;
          case 8: value = *(uint64_t*) ptr; break;
          default:
            assert(false); // Unreachable
        }
        return Bits::constant(type, value);
      }

      static Bits at(const NameMap<Bits>& values, Value* value) {
        if (dynmatch(Const, constant, value)) {
          return Bits(
            constant->type(),
            type_mask(constant->type()),
            constant->value()
          );
        } else if (value->is_named()) {
          NamedValue* named_value = (NamedValue*) value;
          if (named_value->name() >= values.size() || values.at(named_value).type == Type::Void) {
            return Bits(value->type(), 0, 0);
          }
          return values.at(named_value);
        } else if (dynamic_cast<Symbol*>(value) || dynamic_cast<Poison*>(value) ||
                   dynamic_cast<Intrinsic*>(value)) {
          return Bits(value->type(), 0, 0);
        } else {
          assert(false); // Unreachable
          return Bits();
        }
      }

      std::optional<Bits> intersect(const Bits& other) {
        uint64_t resvalue = value | other.value;
        uint64_t either_known = mask | other.mask;
        uint64_t both_known = mask & other.mask;
        if ((value & both_known) == (other.value & both_known)) {
          return Bits(type, either_known, resvalue);
        }
        return {};
      }

      Bits clz() const {
        return unsigned_range(type, metajit::clz(type, umax()), metajit::clz(type, umin()));
      }

      Bits rotate(const Bits& count, bool left) const {
        uint64_t count_mask = type_width(type) - 1;
        if (count.umin() >= type_width(type) || (count.mask & count_mask) != count_mask) {
          return Bits(type, 0, 0);
        }
        uint64_t shift = left ? count.value : -count.value;
        return Bits(type, rotate_left(type, mask, shift), rotate_left(type, value, shift));
      }

      Bits bit_reverse() const {
        return Bits(type, metajit::bit_reverse(type, mask), metajit::bit_reverse(type, value));
      }

      bool and_idempotent_condition(const Bits& b) const {
        // If there is no case where b_i is 0 and a_i is 1 or _, then a & b == a
        return ((b.value ^ type_mask(b.type)) & (~mask | value)) == 0;
      }

      bool or_idempotent_condition(const Bits& b) const {
        // the condition for or is the same, just with arguments swapped
        return b.and_idempotent_condition(*this);
      }

      static Bits eval(Inst* inst, NameMap<Bits>& values) {
        if (dynamic_cast<FreezeInst*>(inst)) {
          return Bits(inst->type(), 0, 0);
        } else if (dynamic_cast<PromoteInst*>(inst) ||
            dynamic_cast<AssumeConstInst*>(inst)) {
          return at(values, inst->arg(0));
        } else if (dynmatch(SelectInst, select, inst)) {
          Bits cond = at(values, select->cond());
          Bits a = at(values, select->arg(1));
          Bits b = at(values, select->arg(2));
          return cond.select(a, b);
        } else if (dynmatch(ClzInst, clz, inst)) {
          return at(values, clz->arg(0)).clz();
        } else if (dynmatch(BitReverseInst, bit_reverse, inst)) {
          return at(values, bit_reverse->arg(0)).bit_reverse();
        } else if (dynmatch(PopcountInst, popcount, inst)) {
          return at(values, popcount->arg(0)).popcount();
        } else if (dynmatch(ResizeUInst, resize_u, inst)) {
          Bits a = at(values, resize_u->arg(0));
          return a.resize_u(resize_u->type());
        } else if (dynmatch(ResizeSInst, resize_u, inst)) {
          Bits a = at(values, resize_u->arg(0));
          return a.resize_s(resize_u->type());
        } else if (dynmatch(ResizeXInst, resize_x, inst)) {
          Bits a = at(values, resize_x->arg(0));
          return a.resize_x(resize_x->type());
        }

        #define binop(name, expr) \
          else if (dynmatch(name, binop, inst)) { \
            Bits a = at(values, binop->arg(0)); \
            Bits b = at(values, binop->arg(1)); \
            return expr; \
          }
        
        binop(AddPtrInst, a + b)
        binop(AddInst, a + b)
        binop(SubInst, a - b)
        binop(MulInst, a * b)
        binop(MulHighUInst, a.mul_high_u(b))
        binop(DivSInst, a.div_s(b))
        binop(DivUInst, a.div_u(b))
        binop(ModSInst, a.mod_s(b))
        binop(ModUInst, a.mod_u(b))

        binop(AndInst, a & b)
        binop(OrInst, a | b)
        binop(XorInst, a ^ b)
        
        binop(RotLInst, a.rotate(b, true))
        binop(RotRInst, a.rotate(b, false))
        binop(ShlInst, a.shl(b))
        binop(ShrUInst, a.shr_u(b))
        binop(ShrSInst, a.shr_s(b))

        binop(EqInst, a.eq(b))
        binop(LtSInst, a.lt_s(b))
        binop(LtUInst, a.lt_u(b))

        #undef binop

        else {
          return Bits(inst->type(), 0, 0);
        }
      }
    };

    class View {
    private:
      const NameMap<Bits>& _values;
    public:
      explicit View(const NameMap<Bits>& values): _values(values) {}

      uint64_t known_zeros(Value* value) const {
        Bits bits = Bits::at(_values, value);
        return bits.mask & ~bits.value;
      }

      uint64_t known_ones(Value* value) const {
        return Bits::at(_values, value).value;
      }
    };

  private:
    Section* _section;
    NameMap<Bits> _values;
  public:
    KnownBits(Section* section): _section(section), _values(section) {
      assert(_section->ordering() >= BlockOrdering::Dominator);
      for (Block* block : *section) {
        for (Arg* arg : block->args()) {
          _values[arg] = Bits(arg->type(), 0, 0);
        }

        for (Inst* inst : *block) {
          _values[inst] = Bits::eval(inst, _values);
        }
      }
    }

    Bits at(Value* value) const {
      return Bits::at(_values, value);
    }

    View view() const { return View(_values); }

    void write(std::ostream& stream) {
      InfoWriter info_writer([&](std::ostream& stream, Inst* inst){
        _values[inst].write(stream);
      });
      _section->write(stream, &info_writer);
    }
  };

  class Interpreter {
  public:
    struct Bits {
      Type type = Type::Void;
      bool is_poison = false;
      uint64_t value = 0;
      
      Bits() {}
      Bits(Type _type, bool _is_poison, uint64_t _value):
        type(_type),
        is_poison(_is_poison),
        value(_value & type_mask(_type)) {}

      static Bits constant(Type type, uint64_t value) {
        return Bits(type, false, value);
      }

      static Bits constant(bool value) {
        return Bits::constant(Type::Bool, value ? 1 : 0);
      }

      static Bits constant(void* ptr) {
        return Bits::constant(Type::Ptr, (uint64_t)(uintptr_t) ptr);
      }

      static Bits constant(float32_t value) {
        return Bits::constant(Type::Float32, bit_cast<uint32_t>(value));
      }

      static Bits constant(float64_t value) {
        return Bits::constant(Type::Float64, bit_cast<uint64_t>(value));
      }

      static Bits poison(Type type) {
        return Bits(type, true, 0);
      }

      std::optional<bool> at(size_t bit) const {
        if (is_poison) {
          return {};
        }
        return (value & (uint64_t(1) << bit)) != 0;
      }

      #define switch_type(op) \
        switch (type) { \
          case Type::Int8: res = (int8_t(a) op int8_t(b)); break; \
          case Type::Int16: res = (int16_t(a) op int16_t(b)); break; \
          case Type::Int32: res = (int32_t(a) op int32_t(b)); break; \
          case Type::Int64: res = (int64_t(a) op int64_t(b)); break; \
          default: assert(false && "Unsupported type"); \
        }

      static Bits div_u(Type type, uint64_t a, uint64_t b) {
        assert(b != 0 && "Division by zero is undefined behaviour");
        return Bits::constant(type, a / b);
      }

      static Bits div_s(Type type, uint64_t a, uint64_t b) {
        assert(b != 0 && "Division by zero is undefined behaviour");
        assert((a != (uint64_t(1) << (type_width(type) - 1)) || b != type_mask(type)) &&
               "Signed division overflow is undefined behaviour");
        uint64_t res = 0;
        switch_type(/)
        return Bits::constant(type, res);
      }

      static Bits mod_u(Type type, uint64_t a, uint64_t b) {
        assert(b != 0 && "Division by zero is undefined behaviour");
        return Bits::constant(type, a % b);
      }

      static Bits mod_s(Type type, uint64_t a, uint64_t b) {
        assert(b != 0 && "Division by zero is undefined behaviour");
        assert((a != (uint64_t(1) << (type_width(type) - 1)) || b != type_mask(type)) &&
               "Signed division overflow is undefined behaviour");
        uint64_t res = 0;
        switch_type(%)
        return Bits::constant(type, res);
      }

      static Bits lt_s(Type type, uint64_t a, uint64_t b) {
        bool res = false;
        switch_type(<)
        return Bits::constant(res);
      }

      static Bits rotate(Type type, uint64_t value, uint64_t count, bool left) {
        if (count >= type_width(type)) {
          return Bits::poison(type);
        }
        return Bits::constant(type, rotate_left(type, value, left ? count : -count));
      }

      static Bits shl(Type type, uint64_t a, uint64_t b) {
        if (b >= type_width(type)) {
          return Bits::poison(type);
        }
        return Bits::constant(type, a << b);
      }

      static Bits shr_u(Type type, uint64_t a, uint64_t b) {
        if (b >= type_width(type)) {
          return Bits::poison(type);
        }
        return Bits::constant(type, a >> b);
      }

      static Bits shr_s(Type type, uint64_t a, uint64_t b) {
        if (b >= type_width(type)) {
          return Bits::poison(type);
        }
        uint64_t res = 0;
        switch_type(>>)
        return Bits::constant(type, res);
      }

      #undef switch_type
      
      #define float_binop(name, expr) \
        static Bits name(Type type, uint64_t _a, uint64_t _b) { \
          switch (type) { \
            case Type::Float32: { \
              float32_t a = bit_cast<float32_t>((uint32_t) _a); \
              float32_t b = bit_cast<float32_t>((uint32_t) _b); \
              return Bits::constant(expr); \
            } \
            case Type::Float64: { \
              float64_t a = bit_cast<float64_t>(_a); \
              float64_t b = bit_cast<float64_t>(_b); \
              return Bits::constant(expr); \
            } \
            default: \
              assert(false && "Unsupported type"); \
              return Bits::constant(type, 0); \
          } \
        }
      
      float_binop(add_f, a + b)
      float_binop(sub_f, a - b)
      float_binop(mul_f, a * b)
      float_binop(div_f, a / b)

      float_binop(lt_f_u, !(a >= b))
      float_binop(lt_f_o, a < b)

      #undef float_binop

      #define propagating_binop(name, result_type, expr) \
        Bits name(const Bits& other) const { \
          if (is_poison || other.is_poison) { \
            return Bits::poison(result_type); \
          } \
          return expr; \
        }
      
      propagating_binop(operator+, type, Bits::constant(type, value + other.value))
      propagating_binop(operator-, type, Bits::constant(type, value - other.value))
      propagating_binop(operator*, type, Bits::constant(type, value * other.value))
      propagating_binop(mul_high_u, type, Bits::constant(type, uint64_t((__uint128_t(value) * other.value) >> type_width(type))))

      propagating_binop(operator&, type, Bits::constant(type, value & other.value))
      propagating_binop(operator|, type, Bits::constant(type, value | other.value))
      propagating_binop(operator^, type, Bits::constant(type, value ^ other.value))

      propagating_binop(eq, Type::Bool, Bits::constant(Type::Bool, value == other.value))
      propagating_binop(lt_u, Type::Bool, Bits::constant(Type::Bool, value < other.value))
      propagating_binop(lt_s, Type::Bool, lt_s(type, value, other.value))

      propagating_binop(rot_l, type, rotate(type, value, other.value, true))
      propagating_binop(rot_r, type, rotate(type, value, other.value, false))
      propagating_binop(shl, type, shl(type, value, other.value))
      propagating_binop(shr_s, type, shr_s(type, value, other.value))
      propagating_binop(shr_u, type, shr_u(type, value, other.value))

      propagating_binop(add_f, type, add_f(type, value, other.value))
      propagating_binop(sub_f, type, sub_f(type, value, other.value))
      propagating_binop(mul_f, type, mul_f(type, value, other.value))
      propagating_binop(div_f, type, div_f(type, value, other.value))

      propagating_binop(lt_f_u, Type::Bool, lt_f_u(type, value, other.value))
      propagating_binop(lt_f_o, Type::Bool, lt_f_o(type, value, other.value))

      #undef propagating_binop

      #define division_binop(name, is_signed) \
        Bits name(const Bits& other) const { \
          assert(!other.is_poison && "Division by poison is undefined behaviour"); \
          if (is_poison) { \
            assert(other.value != 0 && "Division by zero is undefined behaviour"); \
            assert((!is_signed || other.value != type_mask(type)) && \
                   "Signed division overflow is undefined behaviour"); \
            return Bits::poison(type); \
          } \
          return name(type, value, other.value); \
        }

      division_binop(div_u, false)
      division_binop(div_s, true)
      division_binop(mod_u, false)
      division_binop(mod_s, true)

      #undef division_binop

      Bits resize_u(Type to) const {
        if (is_poison) {
          return Bits::poison(to);
        }
        return Bits::constant(to, value);
      }

      Bits resize_s(Type to) const {
        if (is_poison) {
          return Bits::poison(to);
        }
        Bits result = Bits::constant(to, value);
        if (at(type_width(type) - 1).value()) {
          result.value |= type_mask(to) & ~type_mask(type);
        }
        return result;
      }

      Bits resize_x(Type to) const {
        return resize_u(to);
      }

      Bits resize_f(Type to) const {
        if (is_poison) {
          return Bits::poison(to);
        }
        switch (type) {
          case Type::Float32: {
            float32_t a = bit_cast<float32_t>((uint32_t) value);
            return to == Type::Float64 ? Bits::constant((float64_t) a) : Bits::constant(a);
          }
          case Type::Float64: {
            float64_t a = bit_cast<float64_t>(value);
            return to == Type::Float32 ? Bits::constant((float32_t) a) : Bits::constant(a);
          }
          default:
            assert(false && "Unsupported type for resize_f");
            return Bits::constant(to, 0);
        }
      }

      Bits select(const Bits& a, const Bits& b) const {
        if (is_poison) {
          return Bits::poison(a.type);
        }
        if (value) {
          return a;
        } else {
          return b;
        }
      }

      Bits bit_cast_to(Type to) const {
        if (is_poison) {
          return Bits::poison(to);
        }
        return Bits::constant(to, value);
      }

      Bits int_to_float_s(Type to) const {
        if (is_poison) {
          return Bits::poison(to);
        }
        int64_t signed_value;
        switch (type) {
          case Type::Int8: signed_value = (int8_t) value; break;
          case Type::Int16: signed_value = (int16_t) value; break;
          case Type::Int32: signed_value = (int32_t) value; break;
          case Type::Int64: signed_value = (int64_t) value; break;
          default:
            assert(false && "Unsupported type for int_to_float_s");
            return Bits::poison(to);
        }
        switch (to) {
          case Type::Float32: return Bits::constant((float32_t) signed_value);
          case Type::Float64: return Bits::constant((float64_t) signed_value);
          default:
            assert(false && "Unsupported type for int_to_float_s");
            return Bits::poison(to);
        }
      }

      Bits float_to_int_s(Type to) const {
        if (is_poison) {
          return Bits::poison(to);
        }
        float64_t input;
        switch (type) {
          case Type::Float32: input = bit_cast<float32_t>((uint32_t) value); break;
          case Type::Float64: input = bit_cast<float64_t>(value); break;
          default:
            assert(false && "Unsupported type for float_to_int_s");
            return Bits::poison(to);
        }
        float64_t truncated = std::trunc(input);
        float64_t limit = uint64_t(1) << (type_width(to) - 1);
        if (!(truncated >= -limit && truncated < limit)) {
          return Bits::poison(to);
        }
        return Bits::constant(to, (uint64_t) (int64_t) truncated);
      }

      Bits bit_reverse() const {
        if (is_poison) {
          return Bits::poison(type);
        }
        return Bits::constant(type, metajit::bit_reverse(type, value));
      }

      Bits clz() const {
        if (is_poison) {
          return Bits::poison(type);
        }
        return Bits::constant(type, metajit::clz(type, value));
      }

      Bits popcount() const {
        if (is_poison) {
          return Bits::poison(type);
        }
        return Bits::constant(type, __builtin_popcountll(value));
      }

      void store(uint8_t* ptr) {
        assert(!is_poison);
        size_t size = type_size(type);
        assert(size > 0);
        uint64_t bits = value;
        if constexpr (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) {
          bits <<= (sizeof(bits) - size) * 8;
        }
        std::memcpy(ptr, &bits, size);
      }

      static Bits load(uint8_t* ptr, Type type) {
        uint64_t value = 0;
        size_t size = type_size(type);
        assert(size > 0);
        std::memcpy(&value, ptr, size);
        if constexpr (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) {
          value >>= (sizeof(value) - size) * 8;
        }
        return Bits::constant(type, value);
      }

      void write(std::ostream& stream) const {
        if (is_poison) {
          stream << "poison";
        } else {
          size_t bits = type == Type::Bool ? 1 : type_size(type) * 8;
          for (size_t it = bits; it-- > 0; ) {
            stream << (at(it).value() ? '1' : '0');
          }
        }
      }

      bool operator==(const Bits& other) const {
        return type == other.type && is_poison == other.is_poison && value == other.value;
      }

      bool operator!=(const Bits& other) const {
        return !(*this == other);
      }
    };
  private:
    Section* _section;
    NameMap<Bits> _values;
    std::vector<uint8_t*> _alloca_storage;

    // Program Counter
    Block* _block = nullptr;
    Inst* _inst = nullptr;
  public:
    Interpreter(Section* section, const std::vector<Bits>& entry_args):
        _section(section) {
      
      _section->autoname();
      _values.init(_section);
      enter(section->entry(), entry_args);
    }

    ~Interpreter() {
      for (uint8_t* allocation : _alloca_storage) {
        delete[] allocation;
      }
    }

    Section* section() const { return _section; }
    Block* block() const { return _block; }
    Inst* inst() const { return _inst; }

    enum class Event {
      None, Exit, EnterBlock
    };

    static const char* event_name(Event event) {
      static const char* names[] = {
        "None",
        "Exit",
        "EnterBlock"
      };
      return names[(size_t) event];
    }

    Event run_until(Event event) {
      while (true) {
        Event step_event = step();
        if (step_event == event || step_event == Event::Exit) {
          return step_event;
        }
      }
    }

    Event run_for(size_t steps) {
      for (size_t it = 0; it < steps; it++) {
        Event step_event = step();
        if (step_event == Event::Exit) {
          return step_event;
        }
      }
      return Event::None;
    }

    Event run() {
      return run_until(Event::Exit);
    }

    Event step() {
      if (dynmatch(LoadInst, load, _inst)) {
        Bits ptr_bits = at(load->ptr());
        assert(!ptr_bits.is_poison);
        uint8_t* ptr = (uint8_t*) ptr_bits.value + load->offset();
        _values[load] = Bits::load(ptr, load->type());
      } else if (dynmatch(StoreInst, store, _inst)) {
        Bits ptr_bits = at(store->ptr());
        Bits value_bits = at(store->value());
        assert(!ptr_bits.is_poison);
        uint8_t* ptr = (uint8_t*) ptr_bits.value + store->offset();
        value_bits.store(ptr);
        _values[store] = Bits();
      } else if (dynmatch(CondLoadInst, load, _inst)) {
        Bits enable = at(load->enable());
        assert(!enable.is_poison);
        if (enable.value) {
          Bits ptr_bits = at(load->ptr());
          assert(!ptr_bits.is_poison);
          uint8_t* ptr = (uint8_t*) ptr_bits.value + load->offset();
          _values[load] = Bits::load(ptr, load->type());
        } else {
          _values[load] = Bits::poison(load->type());
        }
      } else if (dynmatch(CondStoreInst, store, _inst)) {
        Bits enable = at(store->enable());
        assert(!enable.is_poison);
        if (enable.value) {
          Bits ptr_bits = at(store->ptr());
          Bits value_bits = at(store->value());
          assert(!ptr_bits.is_poison);
          uint8_t* ptr = (uint8_t*) ptr_bits.value + store->offset();
          value_bits.store(ptr);
        }
        _values[store] = Bits();
      } else if (dynmatch(CallInst, call, _inst)) {
        if (dynmatch(Intrinsic, intrinsic, call->callee())) {
          if (intrinsic == Intrinsic::memset) {
            Bits ptr = at(call->arg(1));
            Bits value = at(call->arg(2));
            Bits size = at(call->arg(3));
            assert(!ptr.is_poison && !value.is_poison && !size.is_poison);
            if (size.value != 0) {
              std::memset((void*) (uintptr_t) ptr.value, value.value, size.value);
            }
          } else if (intrinsic == Intrinsic::memcpy) {
            Bits dest = at(call->arg(1));
            Bits source = at(call->arg(2));
            Bits size = at(call->arg(3));
            assert(!dest.is_poison && !source.is_poison && !size.is_poison);
            if (size.value != 0) {
              std::memcpy(
                (void*) (uintptr_t) dest.value,
                (const void*) (uintptr_t) source.value,
                size.value
              );
            }
          } else if (intrinsic == Intrinsic::write_closure) {
            if (call->arg_count() > 2) {
              Bits ptr = at(call->arg(1));
              assert(!ptr.is_poison);
              uint8_t* closure = (uint8_t*) ptr.value;
              size_t size = 0;
              for (size_t it = 2; it < call->arg_count(); it++) {
                Value* value = call->arg(it);
                size_t offset = add_record_field(size, value->type());
                at(value).store(closure + offset);
              }
            }
          } else {
            assert(false && "Unsupported intrinsic in interpreter");
          }
          _values[call] = Bits();
        } else {
          assert(false && "Unsupported call in interpreter");
        }
      } else if (dynmatch(AllocaInst, alloca_inst, _inst)) {
        uint8_t* allocation = new uint8_t[alloca_inst->size()];
        _alloca_storage.push_back(allocation);
        _values[alloca_inst] = Bits::constant(Type::Ptr, (uint64_t) (uintptr_t) allocation);
      } else if (dynmatch(JumpInst, jump, _inst)) {
        std::vector<Bits> args;
        for (Value* arg : jump->args()) {
          args.push_back(at(arg));
        }
        enter(jump->block(), args);
        return Event::EnterBlock;
      } else if (dynmatch(BranchInst, branch, _inst)) {
        Bits cond = at(branch->cond());
        assert(!cond.is_poison);
        if (cond.value != 0) {
          enter(branch->true_block(), {});
        } else {
          enter(branch->false_block(), {});
        }
        return Event::EnterBlock;
      } else if (dynmatch(ExitInst, exit, _inst)) {
        return Event::Exit;
      } else if (dynamic_cast<PromoteInst*>(_inst) ||
                 dynamic_cast<AssumeConstInst*>(_inst)) {
        _values[_inst] = at(_inst->arg(0));
      } else if (dynmatch(SelectInst, select, _inst)) {
        Bits cond = at(select->cond());
        Bits a = at(select->arg(1));
        Bits b = at(select->arg(2));
        _values[_inst] = cond.select(a, b);
      } else if (dynmatch(ResizeUInst, resize_u, _inst)) {
        Bits a = at(resize_u->arg(0));
        _values[_inst] = a.resize_u(resize_u->type());
      } else if (dynmatch(ResizeSInst, resize_u, _inst)) {
        Bits a = at(resize_u->arg(0));
        _values[_inst] = a.resize_s(resize_u->type());
      } else if (dynmatch(ResizeXInst, resize_x, _inst)) {
        Bits a = at(resize_x->arg(0));
        _values[_inst] = a.resize_x(resize_x->type());
      } else if (dynmatch(ResizeFInst, resize_f, _inst)) {
        Bits a = at(resize_f->arg(0));
        _values[_inst] = a.resize_f(resize_f->type());
      } else if (dynmatch(IntToFloatSInst, int_to_float_s, _inst)) {
        Bits a = at(int_to_float_s->arg(0));
        _values[_inst] = a.int_to_float_s(int_to_float_s->type());
      } else if (dynmatch(FloatToIntSInst, float_to_int_s, _inst)) {
        Bits a = at(float_to_int_s->arg(0));
        _values[_inst] = a.float_to_int_s(float_to_int_s->type());
      } else if (dynmatch(BitCastInst, bit_cast, _inst)) {
        _values[_inst] = at(bit_cast->arg(0)).bit_cast_to(bit_cast->type());
      } else if (dynmatch(BitReverseInst, bit_reverse, _inst)) {
        _values[_inst] = at(bit_reverse->arg(0)).bit_reverse();
      } else if (dynmatch(ClzInst, clz, _inst)) {
        _values[_inst] = at(clz->arg(0)).clz();
      } else if (dynmatch(PopcountInst, popcount, _inst)) {
        Bits a = at(popcount->arg(0));
        _values[_inst] = a.popcount();
      } else if (dynmatch(FreezeInst, freeze, _inst)) {
        Bits a = at(freeze->arg(0));
        // Poison is refined to a non-poison value, we choose zero in this case
        if (a.is_poison) {
          _values[_inst] = Bits::constant(a.type, 0);
        } else {
          _values[_inst] = a;
        }
      } else if (dynamic_cast<CommentInst*>(_inst) || dynamic_cast<MetadataInst*>(_inst) ||
                 dynamic_cast<ReentryPointInst*>(_inst)) {
      }

      #define binop(name, expr) \
        else if (dynamic_cast<name*>(_inst)) { \
          Bits a = at(_inst->arg(0)); \
          Bits b = at(_inst->arg(1)); \
          _values[_inst] = expr; \
        }
      
      binop(AddPtrInst, a + b)
      binop(AddInst, a + b)
      binop(SubInst, a - b)
      binop(MulInst, a * b)
      binop(MulHighUInst, a.mul_high_u(b))
      binop(DivSInst, a.div_s(b))
      binop(DivUInst, a.div_u(b))
      binop(ModSInst, a.mod_s(b))
      binop(ModUInst, a.mod_u(b))

      binop(AndInst, a & b)
      binop(OrInst, a | b)
      binop(XorInst, a ^ b)
      
      binop(RotLInst, a.rot_l(b))
      binop(RotRInst, a.rot_r(b))
      binop(ShlInst, a.shl(b))
      binop(ShrUInst, a.shr_u(b))
      binop(ShrSInst, a.shr_s(b))

      binop(EqInst, a.eq(b))
      binop(LtSInst, a.lt_s(b))
      binop(LtUInst, a.lt_u(b))

      binop(AddFInst, a.add_f(b))
      binop(SubFInst, a.sub_f(b))
      binop(MulFInst, a.mul_f(b))
      binop(DivFInst, a.div_f(b))

      binop(LtFUInst, a.lt_f_u(b))
      binop(LtFOInst, a.lt_f_o(b))

      #undef binop
    
      else {
        assert(false && "Unsupported instruction in interpreter");
      }

      _inst = _inst->next();
      return Event::None;
    }

    void enter(Block* block, const std::vector<Bits>& args) {
      assert(args.size() == block->args().size());
      _block = block;
      _inst = *block->begin();
      for (Arg* arg : block->args()) {
        assert(args[arg->index()].type == arg->type());
        _values[arg] = args[arg->index()];
      }
    }

    Bits at(Value* value) const {
      if (dynmatch(Const, constant, value)) {
        return Bits::constant(constant->type(), constant->value());
      } else if (value->is_named()) {
        NamedValue* named_value = (NamedValue*) value;
        assert(named_value->name() < _values.size());
        return _values.at(named_value);
      } else if (dynmatch(Poison, poison, value)) {
        return Bits::poison(poison->type());
      } else {
        assert(false); // Unreachable
        return Bits();
      }
    }
  };

  class UsedBits {
  public:
    struct Bits {
      Type type = Type::Void;
      uint64_t used = 0;

      Bits() {}
      Bits(Type _type, uint64_t _used):
        type(_type), used(_used & type_mask(_type)) {}
      
      static Bits all(Type type) {
        return Bits(type, type_mask(type));
      }

      bool at(size_t bit) const {
        return (used & (uint64_t(1) << bit)) != 0;
      }

      uint64_t shr_u_arg_0(uint64_t shift) {
        return (used << shift) & type_mask(type);
      }

      uint64_t shr_s_arg_0(uint64_t shift) {
        if (shift == 0) {
          return used;
        }
        // the uppermost shift bits are set in this
        uint64_t sign_extend_mask = ((1ull << shift) - 1) << (type_width(type) - shift);
        uint64_t result = (used << shift);
        if (used & sign_extend_mask) {
          // we care about bits that are created by the sign extension.
          // thus we also care about the sign bit
          result |= (1ull << (type_width(type) - 1));
        }
        return result & type_mask(type);
      }

      void write(std::ostream& stream) const {
        size_t bits = type == Type::Bool ? 1 : type_size(type) * 8;
        for (size_t it = bits; it-- > 0; ) {
          stream << (at(it) ? 'U' : '_');
        }
      }
    };
  private:
    Section* _section;
    NameMap<Bits> _values;

    void use(Value* value, uint64_t used) {
      if (value->is_inst()) {
        Inst* inst = (Inst*) value;
        if (_values[inst].type != value->type()) {
          assert(_values[inst].type == Type::Void);
          _values[inst] = Bits(value->type(), 0);
        }
        _values[inst].used |= used & type_mask(value->type());
      }
    }

    void use(Value* value, const Bits& used) {
      use(value, used.used);
    }

    void use_all(Value* value) {
      use(value, Bits::all(value->type()));
    }

    void use_all_args(Inst* inst) {
      for (Value* arg : inst->args()) {
        use_all(arg);
      }
    }
  public:
    UsedBits(Section* section): _section(section), _values(section) {
      assert(_section->ordering() >= BlockOrdering::Dominator);
      for (Block* block : section->rev_range()) {
        for (Inst* inst : block->rev_range()) {
          if (_values[inst].type != inst->type()) {
            assert(_values[inst].type == Type::Void);
            _values[inst] = Bits(inst->type(), 0);
          }
          
          if (dynamic_cast<RotLInst*>(inst) || dynamic_cast<RotRInst*>(inst)) {
            uint64_t used = _values[inst].used;
            if (dynmatch(Const, count, inst->arg(1))) {
              uint64_t shift = count->value();
              use(inst->arg(0), shift < type_width(inst->type()) ?
                rotate_left(inst->type(), used, dynamic_cast<RotLInst*>(inst) ? -shift : shift) : 0);
            } else {
              use(inst->arg(0), used ? type_mask(inst->type()) : 0);
            }
            use_all(inst->arg(1));
          } else if (dynmatch(BitReverseInst, bit_reverse, inst)) {
            use(bit_reverse->arg(0), metajit::bit_reverse(inst->type(), _values[inst].used));
          } else if (dynmatch(ResizeUInst, resize_u, inst)) {
            use(resize_u->arg(0), _values[inst].used);
          } else if (dynmatch(ResizeXInst, resize_x, inst)) {
            use(resize_x->arg(0), _values[inst].used);
          } else if (dynmatch(AndInst, and_inst, inst)) {
            if (dynmatch(Const, const_b, and_inst->arg(1))) {
              use(and_inst->arg(0), _values[inst].used & const_b->value());
            } else {
              use(and_inst->arg(0), _values[inst]);
            }
            use(and_inst->arg(1), _values[inst]);
          } else if (dynmatch(OrInst, or_inst, inst)) {
            if (dynmatch(Const, const_b, or_inst->arg(1))) {
              use(or_inst->arg(0), _values[inst].used & ~const_b->value());
            } else {
              use(or_inst->arg(0), _values[inst]);
            }
            use(or_inst->arg(1), _values[inst]);
          } else if (dynamic_cast<XorInst*>(inst)) {
            // Element-wise instructions
            for (Value* arg : inst->args()) {
              use(arg, _values[inst]);
            }
          } else if (dynmatch(SelectInst, select, inst)) {
            use_all(select->cond());
            use(select->arg(1), _values[inst]);
            use(select->arg(2), _values[inst]);
          } else if (dynamic_cast<AddInst*>(inst) ||
                     dynamic_cast<SubInst*>(inst) ||
                     dynamic_cast<MulInst*>(inst)) {
            uint64_t used = _values[inst].used;
            for (size_t it = 1; it < 64; it *= 2) {
              used |= used >> it;
            }
            for (Value* arg : inst->args()) {
              use(arg, used);
            }
          } else if (dynmatch(ShlInst, shl, inst)) {
            if (dynmatch(Const, shift, shl->arg(1))) {
              uint64_t used = shift->value() < type_width(shl->type()) ?
                _values[inst].used >> shift->value() : 0;
              use(shl->arg(0), used);
            } else {
              use(shl->arg(0), _values[inst].used ? type_mask(shl->type()) : 0);
            }
            use_all(shl->arg(1));
          } else if (dynamic_cast<DivUInst*>(inst) ||
                     dynamic_cast<ModUInst*>(inst)) {
            use(inst->arg(0), _values[inst].used ? type_mask(inst->type()) : 0);
            use_all(inst->arg(1));
          } else if (dynamic_cast<DivSInst*>(inst) ||
                     dynamic_cast<ModSInst*>(inst)) {
            use_all_args(inst);
          } else if (dynamic_cast<ShrUInst*>(inst) ||
                     dynamic_cast<ShrSInst*>(inst)) {
            if (dynmatch(Const, const_b, inst->arg(1))) {
              if (const_b->value() < type_size(inst->type()) * 8) {
                Bits result = _values[inst];
                if (dynamic_cast<ShrUInst*>(inst)) {
                  use(inst->arg(0), result.shr_u_arg_0(const_b->value()));
                } else {
                  assert (dynamic_cast<ShrSInst*>(inst));
                  use(inst->arg(0), result.shr_s_arg_0(const_b->value()));
                }
              } else {
                use(inst->arg(0), 0);
              }
              use_all(inst->arg(1));
            } else {
              use_all_args(inst);
            }
          } else {
            if (inst->has_side_effect() || inst->is_terminator() ||
                dynamic_cast<LoadInst*>(inst) || dynamic_cast<CondLoadInst*>(inst) ||
                dynamic_cast<AllocaInst*>(inst) ||
                dynamic_cast<MetadataInst*>(inst) || _values[inst].used != 0) {
              use_all_args(inst);
            } else {
              for (Value* arg : inst->args()) {
                use(arg, 0);
              }
            }
          }
        }
      }
    }

    Bits at(Value* value) const {
      if (value->is_inst() && ((Inst*) value)->name() < _values.size()) {
        Bits bits = _values.at((Inst*) value);
        if (bits.type == value->type()) {
          return bits;
        }
      }
      return Bits::all(value->type());
    }

    void write(std::ostream& stream) {
      InfoWriter info_writer([&](std::ostream& stream, Inst* inst){
        _values[inst].write(stream);
      });
      _section->write(stream, &info_writer);
    }
  };

  class SaturatingUseCounts {
  private:
    NameMap<uint8_t> _counts;
  public:
    static constexpr uint8_t unknown = 255;

    explicit SaturatingUseCounts(Section* section): _counts(section) {
      for (Block* block : section->rev_range()) {
        for (Inst* inst : block->rev_range()) {
          if (!is_dead(inst)) {
            for (Value* arg : inst->args()) {
              add_use(arg);
            }
          }
        }
      }
    }

    uint8_t at(Value* value) const {
      if (!value->is_named() || ((NamedValue*) value)->name() >= _counts.size()) {
        return unknown;
      }
      return _counts.at((NamedValue*) value);
    }

    bool is_dead(Inst* inst) const {
      return at(inst) == 0 &&
             !inst->has_side_effect() &&
             !inst->is_terminator() &&
             !dynamic_cast<CommentInst*>(inst) &&
             !dynamic_cast<MetadataInst*>(inst);
    }

    void add_use(Value* value) {
      if (at(value) != unknown) {
        _counts.at((NamedValue*) value)++;
      }
    }

    void remove_use(Value* value) {
      if (at(value) != unknown) {
        assert(at(value) > 0);
        _counts.at((NamedValue*) value)--;
      }
    }

    void invalidate(Value* value) {
      if (value->is_named() && ((NamedValue*) value)->name() < _counts.size()) {
        _counts.at((NamedValue*) value) = unknown;
      }
    }
  };

  class Uses {
  public:
    struct Use {
      Inst* inst = nullptr;
      size_t index = 0;

      Use() {}
      Use(Inst* _inst, size_t _index):
        inst(_inst), index(_index) {}
    };
  private:
    Section* _section;
    NameMap<std::vector<Use>> _uses;
  public:
    Uses(Section* section): _section(section), _uses(section) {
      for (Block* block : *section) {
        for (Inst* inst : *block) {
          for (size_t it = 0; it < inst->arg_count(); it++) {
            Value* arg = inst->arg(it);
            if (arg->is_named()) {
              _uses[(NamedValue*) arg].emplace_back(inst, it);
            }
          }
        }
      }
    }

    const std::vector<Use>& at(NamedValue* inst) const {
      return _uses.at(inst);
    }
  };

  class Simplify: public Pass<Simplify> {
  private:
    Section* _section = nullptr;
    Builder _builder;

    template <class Fn>
    bool substitute(const Fn& fn, SaturatingUseCounts* use_counts = nullptr) {
      NameMap<Value*> substs(_section);
      bool changed = false;
      for (Block* block : *_section) {
        for (auto inst_it = block->begin(); inst_it != block->end(); ) {
          Inst* inst = *inst_it;
          inst->substitute_args_iterated(substs);

          if (use_counts && use_counts->is_dead(inst)) {
            inst_it++;
            continue;
          }

          if (inst->is_commutative() && inst->arg_count() == 2 &&
              dynamic_cast<Const*>(inst->arg(0)) &&
              !dynamic_cast<Const*>(inst->arg(1))) {
            Value* constant = inst->arg(0);
            inst->set_arg(0, inst->arg(1));
            inst->set_arg(1, constant);
            changed = true;
          }

          _builder.move_before(block, inst);
          Inst* previous = inst->prev();
          Value* subst = fn(inst);
          if (use_counts) {
            for (Inst* added = inst->prev(); added != previous; added = added->prev()) {
              for (Value* arg : added->args()) {
                use_counts->invalidate(arg);
              }
            }
          }
          if (subst) {
            if (use_counts) {
              use_counts->invalidate(subst);
            }
            substs[inst] = subst;
            inst_it = inst_it.erase();
            changed = true;
          } else {
            inst_it++;
          }
        }
      }
      return changed;
    }
  public:
    Simplify(Section* section, size_t max_iters):
        Pass(section), _section(section), _builder(section) {
      
      assert(_section->ordering() >= BlockOrdering::Dominator);

      bool changed = true;
      for (size_t iter = 0; changed && iter < max_iters; iter++) {
        changed = false;

        section->autoname();
        _builder.set_next_name();
        KnownBits known_bits(section);
        SaturatingUseCounts use_counts(section);

        changed |= substitute([&](Inst* inst) -> Value* {
          if (!inst->has_side_effect() &&
              !inst->is_terminator() &&
              inst->type() != Type::Void &&
              known_bits.at(inst).is_const()) {
            
            assert(known_bits.at(inst).type == inst->type());
            return _builder.build_const(inst->type(), known_bits.at(inst).value);
          }

          if (Value* replacement = _builder.try_simplify(inst, known_bits.view(), use_counts)) {
            return replacement;
          }

          if (dynmatch(CondLoadInst, cond_load, inst)) {
            KnownBits::Bits enable = known_bits.at(cond_load->enable());
            if (enable.is_const()) {
              if (enable.value) {
                return _builder.build_load(cond_load->ptr(), cond_load->type(), cond_load->flags(), cond_load->aliasing(), cond_load->offset());
              }
              return _builder.build_poison(cond_load->type());
            }
          }

          if (dynmatch(CondStoreInst, cond_store, inst)) {
            KnownBits::Bits enable = known_bits.at(cond_store->enable());
            if (enable.is_const()) {
              if (enable.value) {
                return _builder.build_store(cond_store->ptr(), cond_store->value(), cond_store->flags(), cond_store->aliasing(), cond_store->offset());
              }
              return cond_store->ptr();
            }
          }

          if (!is_int_or_bool(inst->type())) {
            if (dynmatch(SelectInst, select, inst)) {
              KnownBits::Bits cond = known_bits.at(select->cond());
              if (cond.is_const()) {
                return select->arg(cond.value ? 1 : 2);
              }
            }
          }
          return nullptr;
        }, &use_counts);

        section->autoname();
        _builder.set_next_name();
        UsedBits used_bits(section);
        SaturatingUseCounts used_use_counts(section);
        
        changed |= substitute([&](Inst* inst) -> Value* {
          if (is_int_or_bool(inst->type()) &&
              !inst->has_side_effect() && !inst->is_terminator() &&
              !dynamic_cast<LoadInst*>(inst) &&
              !dynamic_cast<CondLoadInst*>(inst) &&
              used_bits.at(inst).used == 0) {
            return _builder.build_const(inst->type(), 0);
          }
          return _builder.try_simplify_used_bits(inst, used_bits.at(inst).used, used_use_counts);
        }, &used_use_counts);
      }
    }
  };

  class SimplifyTrace: public metajit::Pass<SimplifyTrace> {
    using Bits = metajit::KnownBits::Bits;
  private:
    metajit::Section* _section = nullptr;
    metajit::Builder _builder;
    NameMap<Bits> _values;
    NameMap<Value*> _substs;
    SaturatingUseCounts _use_counts;
    struct PendingFact {
      Value* value;
      Bits bits;
    };
    std::vector<PendingFact> _pending;
    bool _contradiction = false;

    void _add_subst(Inst* inst, Value* value) {
      _values.ensure_size(_builder.next_name());
      _substs.ensure_size(_builder.next_name());
      _use_counts.invalidate(value);
      _substs[inst] = value;
    }

    Value* _resolve_subst(Value* value) {
      return resolve_substitution(value, _substs);
    }

    void _substitute_args(Inst* inst) {
      inst->substitute_args_iterated(_substs);
    }

    bool _refresh_arguments(Inst* inst) {
      for (size_t index = 0; index < inst->arg_count(); index++) {
        Value* arg = inst->arg(index);
        if (!arg->is_inst() || !is_int_or_bool(arg->type())) {
          continue;
        }
        Bits bits = Bits::at(_values, arg);
        if (!bits.is_const()) {
          auto refined = bits.intersect(Bits::eval((Inst*) arg, _values));
          if (!refined.has_value()) {
            _contradiction = true;
            return false;
          }
          bits = refined.value();
          _values[(Inst*) arg] = bits;
        }
        if (bits.is_const()) {
          inst->set_arg(index, _builder.build_const(arg->type(), bits.value));
        }
      }
      return true;
    }

  public:

    SimplifyTrace(metajit::Section* section, metajit::Chain* chain):
                   Pass(section), _section(section), _builder(section),
                   _values(section), _substs(section), _use_counts(section) {
      if (chain->size() == 0) {
        return;
      }

      _builder.set_next_name();
      _init_values();
      BlockMap<size_t> incoming(section);
      for (Block* block : *section) {
        if (dynmatch(BranchInst, branch, block->terminator())) {
          incoming[branch->true_block()]++;
          incoming[branch->false_block()]++;
        } else if (dynmatch(JumpInst, jump, block->terminator())) {
          incoming[jump->block()]++;
        }
      }
      for (size_t index = 1; index < chain->size(); index++) {
        assert(incoming[chain->at(index)] == 1);
      }
      for (size_t index = 0; index < chain->size(); index++) {
        Block* block = chain->at(index);
        for (auto inst_it = block->begin(); inst_it != block->end(); ) {
          Inst* inst = *inst_it;
          _substitute_args(inst);
          if (_use_counts.is_dead(inst)) {
            inst_it++;
            continue;
          }
          if (!_refresh_arguments(inst)) {
            return;
          }
          _builder.move_before(block, inst);

          if (dynmatch(CondStoreInst, cond_store, inst)) {
            if (dynmatch(Const, enable_const, cond_store->enable())) {
              Inst* previous = inst->prev();
              if (enable_const->value()) {
                _builder.build_store(cond_store->ptr(), cond_store->value(), cond_store->flags(), cond_store->aliasing(), cond_store->offset());
              }
              for (Inst* added = inst->prev(); added != previous; added = added->prev()) {
                for (Value* arg : added->args()) {
                  _use_counts.invalidate(arg);
                }
              }
              inst_it = inst_it.erase();
              continue;
            }
          }

          if (dynmatch(CondLoadInst, cond_load, inst)) {
            if (dynmatch(Const, enable_const, cond_load->enable())) {
              Inst* previous = inst->prev();
              Value* replacement;
              if (enable_const->value()) {
                replacement = _builder.build_load(cond_load->ptr(), cond_load->type(), cond_load->flags(), cond_load->aliasing(), cond_load->offset());
              } else {
                replacement = _builder.build_poison(cond_load->type());
              }
              _add_subst(cond_load, replacement);
              for (Inst* added = inst->prev(); added != previous; added = added->prev()) {
                for (Value* arg : added->args()) {
                  _use_counts.invalidate(arg);
                }
              }
              inst_it++;
              continue;
            }
          }

          if (inst->has_side_effect() ||
              inst->is_terminator() ||
              inst->type() == Type::Void ||
              inst->type() == Type::Ptr) {
            inst_it++;
            continue;
          }
          Bits bits = Bits::eval(inst, _values);
          _values[inst] = bits;
          Inst* previous = inst->prev();
          if (bits.is_const()) {
            _add_subst(inst, _builder.build_const(inst->type(), bits.value));
          } else if (Value* replacement = _builder.try_simplify(inst, KnownBits::View(_values), _use_counts)) {
            _add_subst(inst, replacement);
          } else if (!is_int_or_bool(inst->type())) {
            if (dynmatch(SelectInst, select, inst)) {
              KnownBits::Bits cond = Bits::at(_values, select->cond());
              if (cond.is_const()) {
                _add_subst(inst, select->arg(cond.value ? 1 : 2));
              }
            }
          }
          for (Inst* added = inst->prev(); added != previous; added = added->prev()) {
            for (Value* arg : added->args()) {
              _use_counts.invalidate(arg);
            }
          }
          inst_it++;
        }
        if (index + 1 == chain->size()) {
          break;
        }
        Block* next = chain->at(index + 1);
        if (dynmatch(BranchInst, branch, block->terminator())) {
          if (branch->true_block() == next) {
            if (!propagate_backwards(branch->cond(), Bits::constant(true))) {
              return;
            }
          } else if (branch->false_block() == next) {
            if (!propagate_backwards(branch->cond(), Bits::constant(false))) {
              return;
            }
          }
        }
      }
      _merge_constant_branches(chain, incoming);
    }

    void _merge_constant_branches(Chain* chain, BlockMap<size_t>& incoming) {
      for (size_t index = chain->size() - 1; index > 0; index--) {
        Block* block = chain->at(index - 1);
        Block* next = chain->at(index);
        if (dynmatch(BranchInst, branch, block->terminator())) {
          if (dynmatch(Const, cond, branch->cond())) {
            Block* taken = cond->value() ? branch->true_block() : branch->false_block();
            Block* untaken = cond->value() ? branch->false_block() : branch->true_block();
            if (taken == next) {
              block->remove(branch);
              Inst* first = *next->begin();
              Inst* last = *next->rbegin();
              next->remove(first, last);
              block->add(first, last);
              _section->remove(next);
              if (--incoming[untaken] == 0 && untaken->successors().empty()) {
                _section->remove(untaken);
              }
            }
          }
        }
      }

      Chain remaining;
      for (Block* block : *chain) {
        if (block->begin() != block->end()) {
          remaining.add(block);
        }
      }
      *chain = remaining;
    }

    void _init_values() {
      for (Block* block : *_section) {
        for (Arg* arg : block->args()) {
          _values[arg] = Bits(arg->type(), 0, 0);
        }
        for (Inst* inst : *block) {
          _values[inst] = Bits(inst->type(), 0, 0);
        }
      }
    }

    bool propagate_backwards(Value* value, const Bits& newinfo) {
      _enqueue(value, newinfo);
      while (!_contradiction && !_pending.empty()) {
        PendingFact fact = _pending.back();
        _pending.pop_back();
        _propagate_one(fact.value, fact.bits);
      }
      return !_contradiction;
    }

  private:
    void _enqueue(Value* value, const Bits& bits) {
      if (_contradiction) {
        return;
      }
      if (value->is_named() && ((NamedValue*) value)->name() >= _values.size()) {
        return;
      }
      Bits old_bits = Bits::at(_values, value);
      auto refined = old_bits.intersect(bits);
      if (!refined.has_value()) {
        _contradiction = true;
        return;
      }
      if (refined.value() == old_bits) {
        return;
      }
      _pending.push_back({value, bits});
    }

    void _enqueue(Value* value, const std::optional<Bits>& bits) {
      if (bits.has_value()) {
        _enqueue(value, bits.value());
      } else {
        _contradiction = true;
      }
    }

    void _propagate_lt(Value* left, Value* right, const Bits& result, uint64_t flip) {
      assert(result.is_const());
      Bits x = Bits::at(_values, left);
      Bits y = Bits::at(_values, right);
      // use unsigned bounds directly for known nonnegative operands
      if ((x.mask & y.mask & flip) != 0 && ((x.value | y.value) & flip) == 0) {
        flip = 0;
      }
      // flip the sign bit for signed bounds, then flip inferred facts back on enqueue
      Bits bias = Bits::constant(left->type(), flip);
      x = x ^ bias;
      y = y ^ bias;
      uint64_t xmax = x.umax();
      uint64_t ymax = y.umax();
      if (result.value == 1) {
        if (x.umin() >= ymax) {
          _contradiction = true;
          return;
        }
        _enqueue(left, Bits::unsigned_upper_bound(left->type(), ymax - 1) ^ bias);
        _enqueue(right, Bits::unsigned_lower_bound(right->type(), x.umin() + 1) ^ bias);
      } else {
        if (xmax < y.umin()) {
          _contradiction = true;
          return;
        }
        _enqueue(left, Bits::unsigned_lower_bound(left->type(), y.umin()) ^ bias);
        _enqueue(right, Bits::unsigned_upper_bound(right->type(), xmax) ^ bias);
      }
    }

    void _propagate_one(Value* value, const Bits& newinfo) {
      Bits old_bits = Bits::at(_values, value);
      auto maybe_bits = old_bits.intersect(newinfo);
      if (!maybe_bits.has_value()) {
        _contradiction = true;
        return;
      }
      Bits bits = maybe_bits.value();

      assert(!dynamic_cast<Const*>(value));
      if (old_bits == bits) {
        return;
      }
      if (dynmatch(NamedValue, val, value)) {
        _values[val] = bits;
        if (bits.is_const()) {
          _substs[val] = _builder.build_const(val->type(), bits.value);
        }
      }
      if (dynmatch(EqInst, eq, value)) {
        if (bits.is_const() && bits.value == 1) {
          Bits arg0 = Bits::at(_values, eq->arg(0));
          Bits arg1 = Bits::at(_values, eq->arg(1));
          auto common = arg0.intersect(arg1);
          _enqueue(eq->arg(0), common);
          _enqueue(eq->arg(1), common);
        } else if (bits.is_const() && eq->arg(0)->type() == Type::Bool) {
          Bits arg0 = Bits::at(_values, eq->arg(0));
          Bits arg1 = Bits::at(_values, eq->arg(1));
          if (arg0.is_const()) {
            _enqueue(eq->arg(1), Bits::constant(!arg0.value));
          }
          if (arg1.is_const()) {
            _enqueue(eq->arg(0), Bits::constant(!arg1.value));
          }
        }
      } else if (dynmatch(LtUInst, lt, value)) {
        _propagate_lt(lt->arg(0), lt->arg(1), bits, 0);
      } else if (dynmatch(LtSInst, lt, value)) {
        uint64_t sign = uint64_t(1) << (type_width(lt->arg(0)->type()) - 1);
        _propagate_lt(lt->arg(0), lt->arg(1), bits, sign);
      } else if (dynmatch(AndInst, andinst, value)) {
        auto arg0 = bits.and_backwards(Bits::at(_values, andinst->arg(1)));
        _enqueue(andinst->arg(0), arg0);
        auto arg1 = bits.and_backwards(Bits::at(_values, andinst->arg(0)));
        _enqueue(andinst->arg(1), arg1);
      } else if (dynmatch(OrInst, orinst, value)) {
        auto arg0 = bits.or_backwards(Bits::at(_values, orinst->arg(1)));
        _enqueue(orinst->arg(0), arg0);
        auto arg1 = bits.or_backwards(Bits::at(_values, orinst->arg(0)));
        _enqueue(orinst->arg(1), arg1);
      } else if (dynmatch(SubInst, sub, value)) {
        Bits arg0 = bits + Bits::at(_values, sub->arg(1));
        _enqueue(sub->arg(0), arg0);
        Bits arg1 = Bits::at(_values, sub->arg(0)) - bits;
        _enqueue(sub->arg(1), arg1);
      } else if (dynmatch(AddInst, add, value)) {
        Bits arg0 = bits - Bits::at(_values, add->arg(1));
        _enqueue(add->arg(0), arg0);
        Bits arg1 = bits - Bits::at(_values, add->arg(0));
        _enqueue(add->arg(1), arg1);
      } else if (dynmatch(XorInst, add, value)) {
        // xor is its own inverse
        Bits arg0 = bits ^ Bits::at(_values, add->arg(1));
        _enqueue(add->arg(0), arg0);
        Bits arg1 = bits ^ Bits::at(_values, add->arg(0));
        _enqueue(add->arg(1), arg1);
      } else if (dynmatch(ShlInst, shl, value)) {
        Bits arg1 = Bits::at(_values, shl->arg(1));
        if (arg1.is_const()) {
          auto arg0 = bits.shl_backwards(arg1.value);
          _enqueue(shl->arg(0), arg0);
        }
      } else if (dynmatch(ShrUInst, shr, value)) {
        Bits arg1 = Bits::at(_values, shr->arg(1));
        if (arg1.is_const()) {
          auto arg0 = bits.shr_u_backwards(arg1.value);
          _enqueue(shr->arg(0), arg0);
        }
      } else if (dynmatch(SelectInst, select, value)) {
        Bits cond = Bits::at(_values, select->cond());
        if (cond.is_const()) {
          return _enqueue(select->arg(cond.value ? 1 : 2), bits);
        }
        Bits arg1 = Bits::at(_values, select->arg(1));
        Bits equal1 = arg1.eq(bits);
        if (equal1.is_const() && !equal1.value) {
          _enqueue(select->arg(2), bits);
          _enqueue(select->arg(0), Bits::constant(Type::Bool, 0));
        } else {
          Bits arg2 = Bits::at(_values, select->arg(2));
          Bits equal2 = arg2.eq(bits);
          if (equal2.is_const() && !equal2.value) {
            _enqueue(select->arg(1), bits);
            _enqueue(select->arg(0), Bits::constant(Type::Bool, 1));
          }
        }
      } else if (dynmatch(ResizeUInst, resize, value)) {
        Value* arg = resize->arg(0);
        // we also need to use resize_x here,
        // we don't know which bits got removed on narrowing
        return _enqueue(arg, bits.resize_x(arg->type()));
      } else if (dynmatch(ResizeXInst, resize, value)) {
        Value* arg = resize->arg(0);
        return _enqueue(arg, bits.resize_x(arg->type()));
      }
      return;
    }
  };

  class Loop {
  private:
    Section* _section = nullptr;
    Block* _header = nullptr;
    Block* _extent = nullptr;
    Block* _preheader = nullptr;

    // Loop has only a single backedge and no internal branches.
    // The extent block terminates with a jump to the header.
    Chain* _chain = nullptr;
  public:
    Loop(Section* section, Block* header, Block* extent):
        _section(section), _header(header), _extent(extent) {}

    Section* section() const { return _section; }

    Block* header() const { return _header; }
    Block* extent() const { return _extent; }
    void set_extent(Block* extent) { _extent = extent; }

    Block* preheader() const { return _preheader; }
    void set_preheader(Block* preheader) { _preheader = preheader; }

    Chain* chain() const { return _chain; }
    void set_chain(Chain* chain) {
      assert(chain->front() == _header);
      assert(chain->back() == _extent);
      _chain = chain;
    }

    using iterator = decltype(_section->begin());

    lwir::Range<iterator> range() {
      iterator begin = _section->begin().at(_header);
      iterator end = _section->begin().at(_extent);
      end++;
      return lwir::Range(begin, end);
    }

    size_t first_name() const {
      return (*_header->begin())->name();
    }
  };

  // Promotes memory accesses with exact aliasing inside the loop to registers.
  class ChainLoopMem2Reg: public Pass<ChainLoopMem2Reg> {
  private:
    Loop* _loop;
  public:
    ChainLoopMem2Reg(Loop* loop):
        Pass(loop->section()),
        _loop(loop) {
      
      assert(loop->section()->ordering() >= BlockOrdering::Natural);

      assert(loop->chain());
      assert(loop->preheader());

      for (Block* block : *loop->chain()) {
        for (Inst* inst : *block) {
          if (dynmatch(StoreInst, store, inst);
              (dynamic_cast<CallInst*>(inst) && inst->has_side_effect()) || dynamic_cast<CondStoreInst*>(inst) ||
              (store && store->aliasing() == 0)) {
            // Conservative: calls can touch memory backing promoted aliases.
            return;
          }
        }
      }

      ExpandingVector<Value*> current_values;
      NameMap<Value*> substs(loop->section());

      std::vector<Arg*> args; // Header args
      std::vector<Value*> initial; // Preheader jump args
      std::vector<AliasingGroup> arg_groups; // Aliasing groups for each header arg, used for backedge
      size_t index = loop->header()->args().size();

      Builder builder(loop->section());
      builder.move_before(loop->preheader(), loop->preheader()->terminator());

      for (Block* block : *loop->chain()) {
        for (auto inst_it = block->begin(); inst_it != block->end(); ) {
          Inst* inst = *inst_it;
          inst->substitute_args(substs);

          if (dynmatch(LoadInst, load, inst)) {
            if (load->aliasing() < 0 && !load->could_trap() && !load->is_volatile()) {
              if (!current_values[-load->aliasing()]) {
                bool is_ptr_loop_invariant = !load->ptr()->is_named() || ((NamedValue*) load->ptr())->name() < loop->first_name();
                if (is_ptr_loop_invariant) {
                  inst_it = inst_it.erase();
                  Arg* arg = builder.alloc_arg(load->type(), index++);
                  args.push_back(arg);
                  initial.push_back(load);
                  arg_groups.push_back(load->aliasing());
                  builder.insert_named(load);
                  current_values[-load->aliasing()] = arg;
                } else {
                  current_values[-load->aliasing()] = load;
                  inst_it++;
                }
              } else {
                inst_it = inst_it.erase();
              }
              substs[load] = current_values[-load->aliasing()];
              continue;
            }
          } else if (dynmatch(StoreInst, store, inst)) {
            if (store->aliasing() < 0) {
              current_values[-store->aliasing()] = store->value();
            }
          }

          inst_it++;
        }
      }

      builder.add_args_to_block(loop->header(), args);

      dynmatch(JumpInst, preheader_jump, loop->preheader()->terminator());
      assert(preheader_jump);
      builder.add_args_to_jump(preheader_jump, initial);

      std::vector<Value*> backedge_values;
      for (AliasingGroup group : arg_groups) {
        Value* value = current_values[-group];
        assert(value);
        backedge_values.push_back(value);
      }

      dynmatch(JumpInst, extent_jump, loop->extent()->terminator());
      assert(extent_jump);
      builder.add_args_to_jump(extent_jump, backedge_values);

      for (Block* block : *loop->section()) {
        if (block == loop->preheader()) {
          continue;
        }
        for (Inst* inst : *block) {
          inst->substitute_args(substs);
        }
      }
    }
  };

  class LoopInvCodeMotion: public Pass<LoopInvCodeMotion> {
  private:
    Loop* _loop;
    NameMap<bool> _invariant;
  public:
    LoopInvCodeMotion(Loop* loop):
        Pass(loop->section()),
        _loop(loop),
        _invariant(loop->section()) {
      
      assert(loop->section()->ordering() >= BlockOrdering::Natural);
      
      assert(loop->preheader());
      assert(loop->preheader()->terminator());

      if (loop->chain()) {
        apply(*loop->chain());
      } else {
        apply(loop->range());
      }
    }

  private:
    template <class Blocks>
    void apply(const Blocks& blocks) {
      // ExpandingVector<bool> does not work due to std::vector<bool>
      ExpandingVector<uint8_t> stores;
      bool has_unknown_memory_write = false;
      for (Block* block : blocks) {
        for (Inst* inst : *block) {
          if (dynmatch(StoreInst, store, inst)) {
            if (store->aliasing() < 0) {
              stores[-store->aliasing()] = 1;
            } else if (store->aliasing() == 0) {
              has_unknown_memory_write = true;
            }
          } else if ((dynamic_cast<CallInst*>(inst) && inst->has_side_effect()) ||
                     dynamic_cast<CondStoreInst*>(inst) || is_lifetime_marker(inst)) {
            has_unknown_memory_write = true;
          }
        }
      }

      Builder builder(_loop->section());
      builder.move_before(_loop->preheader(), _loop->preheader()->terminator());

      for (Block* block : blocks) {
        for (auto inst_it = block->begin(); inst_it != block->end(); ) {
          Inst* inst = *inst_it;

          if (inst->has_side_effect() ||
              inst->could_trap() ||
              inst->is_terminator() ||
              dynamic_cast<StoreInst*>(inst) ||
              dynamic_cast<CondLoadInst*>(inst) ||
              dynamic_cast<CommentInst*>(inst) ||
              dynamic_cast<MetadataInst*>(inst)) {
            inst_it++;
            continue;
          }

          bool invariant = true;

          for (Value* arg : inst->args()) {
            if (!is_invariant(arg)) {
              invariant = false;
              break;
            }
          }

          if (invariant) {
            if (dynmatch(LoadInst, load, inst)) {
              invariant = load->flags().has(LoadFlags::Pure) ||
                          (!has_unknown_memory_write && load->aliasing() < 0 &&
                           !stores[-load->aliasing()]);
            }
          }

          if (invariant) {
            _invariant[inst] = true;
            inst_it = inst_it.erase();
            builder.insert_named(inst);
          } else {
            inst_it++;
          }
        }
      }
    }

  public:
    bool is_invariant(Value* value) const {
      if (value->is_inst()) {
        Inst* inst = (Inst*) value;
        if (inst->name() < _loop->first_name()) {
          return true;
        } else {
          return _invariant.at(inst);
        }
      }
      return true;
    }
  };

  class SimplifyCFG: public Pass<SimplifyCFG> {
  private:
    Section* _section;
    std::vector<std::vector<Block*>> incoming;
    std::map<Value*, Value*> substs;
    std::vector<bool> removed;
    std::vector<bool> scheduled;
    std::unordered_set<Block*> externally_used_args;
    std::queue<Block*> todo;
    std::unordered_set<Block*> threaded;
    Builder builder;
    bool changes = false;

    void _compute_incoming(std::vector<std::vector<Block*>>& result) {
      for (Block* block : *_section) {
        for (Block* succ : block->successors()) {
          result[succ->name()].push_back(block);
        }
      }
    }

    #ifdef METAJIT_SLOW_ASSERTS
    void verify_incoming() {
      std::vector<std::vector<Block*>> expected(incoming.size());
      _compute_incoming(expected);
      for (size_t i = 0; i < incoming.size(); i++) {
        auto actual = incoming[i];
        auto exp = expected[i];
        std::sort(actual.begin(), actual.end());
        std::sort(exp.begin(), exp.end());
        if (actual != exp) {
          std::cerr << "Incoming mismatch for block " << i << "\n";
          std::cerr << "Actual: ";
          for (Block* b : actual) std::cerr << b->name() << " ";
          std::cerr << "\nExpected: ";
          for (Block* b : exp) std::cerr << b->name() << " ";
          std::cerr << "\n";
          assert(false);
        }
      }
    }
    #endif

    void remove(Block* block) {
      assert (!removed[block->name()]);
      removed[block->name()] = true;
      auto succs = block->successors();
      for (Block* succ : succs) {
        remove_from_incoming(block, succ);
      }
      _section->remove(block);
      incoming[block->name()].clear();
      changes = true;
    }

    void remove_from_incoming(Block* from, Block* to) {
      auto& to_incoming = incoming[to->name()];
      auto it = std::find(to_incoming.begin(), to_incoming.end(), from);
      assert (it != to_incoming.end());
      to_incoming.erase(it);
      // if to has no more incoming edges and is not the entry, we can remove it
      if (to != _section->entry() && to_incoming.empty()) {
        remove(to);
      }
    }

    bool is_same_jump(JumpInst* jump1, JumpInst* jump2) {
      if (jump1->block() != jump2->block()) {
        return false;
      }
      assert (jump1->args().size() == jump2->args().size());
      for (size_t it = 0; it < jump1->args().size(); it++) {
        Value* arg1 = jump1->args().at(it);
        Value* arg2 = jump2->args().at(it);
        if (arg1 != arg2 && (arg1->is_named() || !arg1->equals(arg2))) {
          return false;
        }
      }
      return true;
    }

    std::optional<JumpInst*> get_jump_thread_target(Block* block) const {
      assert (!block->empty());
      if (!block->args().empty() && externally_used_args.find(block) != externally_used_args.end()) {
        return {};
      }
      if (dynmatch(JumpInst, jump, *block->begin())) {
        if (jump->block() == block) {
            return {};
        }
        return {jump};
      }
      return {};
    }

    void replace_cond_with_const(Value* cond, uint64_t const_value, Block* target) {
      if (target == _section->entry()) {
        return;
      }
      Value* replacement = nullptr;
      for (Inst* inst : *target) {
        auto _args = inst->args();
        for (size_t it = 0; it < _args.size(); it++) {
          Value* arg = _args.at(it);
          if (arg == cond) {
            if (!replacement) {
              replacement = builder.build_const(Type::Bool, const_value);
            }
            inst->set_arg(it, replacement);
            changes = true;
          }
        }
      }
    }

    bool thread_branch_target(Block* block, BranchInst* branch, bool is_true) {
      Block* target = is_true ? branch->true_block() : branch->false_block();
      if (target == block) {
        return false;
      }
      assert (!target->empty());
      auto jump_opt = get_jump_thread_target(target);
      if (jump_opt.has_value()) {
        JumpInst* jump = jump_opt.value();
        Block* final_target = jump->block();
        if (jump->arg_count() == 0 &&
            target->args().size() == 0 &&
            threaded.find(final_target) == threaded.end()) {
          threaded.insert(target);
          if (is_true) {
            branch->set_true_block(final_target);
          } else {
            branch->set_false_block(final_target);
          }
          incoming[final_target->name()].push_back(block);
          remove_from_incoming(block, target);
          changes = true;
          return true;
        }
      }
      return false;
    }

    void schedule_predecessors(Block* block) {
      for (Block* pred : incoming[block->name()]) {
        if (!scheduled[pred->name()]) {
          todo.push(pred);
          scheduled[pred->name()] = true;
        }
      }
    }

  public:
    SimplifyCFG(Section* section): Pass(section), _section(section), incoming(section->block_count()),
        builder(section) {
      assert(_section->ordering() >= BlockOrdering::Dominator);
      _compute_incoming(incoming);

      NameMap<Block*> arg_blocks(section);
      for (Block* block : *section) {
        for (Arg* arg : block->args()) {
          arg_blocks[arg] = block;
        }
      }
      for (Block* block : *section) {
        for (Inst* inst : *block) {
          for (Value* value : inst->args()) {
            if (dynmatch(Arg, arg, value)) {
              Block* defining_block = arg_blocks[arg];
              if (defining_block != block) {
                externally_used_args.insert(defining_block);
              }
            }
          }
        }
      }

      for (Block* block : *_section) {
        todo.push(block);
        removed.push_back(false);
        scheduled.push_back(true);
      }

      while (todo.size() > 0) {
        Block* block = todo.front();
        todo.pop();
        scheduled[block->name()] = false;
        threaded.clear();
        if (removed.at(block->name())) {
          continue;
        }
        // remove unreachable blocks
        if (block != _section->entry() && incoming[block->name()].empty()) {
          remove(block);
          continue;
        }
        while (!removed.at(block->name())) {
          if (dynmatch(BranchInst, branch, block->terminator())) {
            Value* cond = branch->cond();
            // if the targets are both the same, we can replace with a jump
            if (branch->true_block() == branch->false_block()) {
              Block* target = branch->true_block();
              builder.move_before(block, block->terminator());
              builder.build_jump(target);
              block->remove(block->terminator());
              // incoming is a bit tricky. it contains block twice. we remove it once
              auto& target_incoming = incoming[target->name()];
              auto it = std::find(target_incoming.begin(), target_incoming.end(), block);
              assert (it != target_incoming.end());
              target_incoming.erase(it);
              // check that it's still there once
              assert (std::find(target_incoming.begin(), target_incoming.end(), block) != target_incoming.end());
              changes = true;
              schedule_predecessors(block);
              continue;
            }
            // if the condition is constant, we can just jump to the taken branch
            if (dynmatch(Const, const_cond, cond)) {
              Block* target = const_cond->value() != 0 ? branch->true_block() : branch->false_block();
              builder.move_before(block, block->terminator());
              builder.build_jump(target);
              block->remove(block->terminator());
              // remove from incoming of the other block
              Block* other = const_cond->value() != 0 ? branch->false_block() : branch->true_block();
              remove_from_incoming(block, other);
              changes = true;
              schedule_predecessors(block);
              continue;
            }

            // jump-thread the two branches, if they go to a jump with no args
            if (thread_branch_target(block, branch, true) ||
                thread_branch_target(block, branch, false)) {
              continue;
            }

            // if the two branches go to blocks that have only identical jumps,
            // the branch is unnecessary. replace it with the jump
            auto t_jump_opt = get_jump_thread_target(branch->true_block());
            auto f_jump_opt = get_jump_thread_target(branch->false_block());
            if (t_jump_opt.has_value() && f_jump_opt.has_value() &&
                    is_same_jump(t_jump_opt.value(), f_jump_opt.value())) {
              JumpInst* t_jump = t_jump_opt.value();
              JumpInst* f_jump = f_jump_opt.value();
              builder.move_before(block, branch);
              builder.build_jump(t_jump->block(), t_jump->args());
              incoming[t_jump->block()->name()].push_back(block);
              block->remove(branch);
              remove_from_incoming(block, branch->true_block());
              remove_from_incoming(block, branch->false_block());
              changes = true;
              schedule_predecessors(block);
              continue;
            }

            // if the true_block and false_block have only one incoming edge (from this block),
            // we can replace the condition with a constant in the respective block
            // (in theory we should use the dominator tree to check this, but that would be more expensive)
            if (incoming[branch->true_block()->name()].size() == 1) {
              replace_cond_with_const(cond, 1, branch->true_block());
            }
            if (incoming[branch->false_block()->name()].size() == 1) {
              replace_cond_with_const(cond, 0, branch->false_block());
            }
          } else if (dynmatch(JumpInst, jump, block->terminator())) {
            Block* target = jump->block();
            if (target == block) {
              break;
            }
            // if the target block only has one incoming edge, we can merge it with the current block
            if (target != _section->entry() && incoming[target->name()].size() == 1) {
              if (externally_used_args.find(target) != externally_used_args.end()) {
                externally_used_args.insert(block);
              }
              for (size_t i = 0; i < target->args().size(); i++) {
                Arg* target_arg = target->args().at(i);
                Value* value = resolve_substitution(jump->arg(i), substs);
                if (dynmatch(Arg, arg, value)) {
                  if (arg->index() < target->args().size() && target->args().at(arg->index()) == arg) {
                    value = builder.build_poison(target_arg->type());
                  }
                }
                substs[target_arg] = value;
              }
              for (Inst* inst : *target) {
                inst->substitute_args_iterated(substs);
              }

              auto target_successors = target->successors();

              block->remove(jump);
              Inst* first_inst = *target->begin();
              Inst* last_inst = target->terminator();
              target->remove(first_inst, last_inst);
              block->add(first_inst, last_inst);

              for (Block* succ : target_successors) {
                incoming[succ->name()].push_back(block);
                remove_from_incoming(target, succ);
              }
              remove(target);
              changes = true;
              schedule_predecessors(block);
              continue;
            }
            // do jump-threading: if the target block only has a single instruction,
            // which is a jump, we can just jump to the final target.
            auto jump_opt = get_jump_thread_target(target);
            if (jump_opt.has_value()) {
              JumpInst* target_jump = jump_opt.value();
              Block* final_target = target_jump->block();
              if (incoming[final_target->name()].size() > 1 && threaded.find(final_target) == threaded.end()) {
                threaded.insert(target);
                std::map<Value*, Value*> local_substs;
                for (size_t i = 0; i < target->args().size(); i++) {
                  local_substs[target->args().at(i)] = jump->arg(i);
                }
                std::vector<Value*> new_args;
                for (Value* final_arg : target_jump->args()) {
                  Value* resolved = final_arg;
                  if (local_substs.find(final_arg) != local_substs.end()) {
                    resolved = local_substs.at(final_arg);
                  }
                  new_args.push_back(resolved);
                }
                builder.move_before(block, jump);
                builder.build_jump(final_target, new_args);
                block->remove(jump);
                incoming[final_target->name()].push_back(block);
                remove_from_incoming(block, target);
                // target's incoming count dropped by 1; if it now has exactly one
                // predecessor, that predecessor becomes eligible for block merging
                if (!removed[target->name()] && incoming[target->name()].size() == 1) {
                  Block* remaining_pred = incoming[target->name()][0];
                  if (!scheduled[remaining_pred->name()]) {
                    todo.push(remaining_pred);
                    scheduled[remaining_pred->name()] = true;
                  }
                }
                schedule_predecessors(block);
                changes = true;
                continue;
              }
            }
          }
          break;
        }
        #ifdef METAJIT_SLOW_ASSERTS
        verify_incoming();
        #endif
      }
      if (changes) {
        if (substs.size()) {
          for (Block* block : *_section) {
            for (Inst* inst : *block) {
              inst->substitute_args_iterated(substs);
            }
          }
        }
        _section->set_ordering(BlockOrdering::None);
        _section->order_blocks(BlockOrdering::Natural);
      }
    }
  };


  class BindingTimeGroups {
  public:
    static constexpr size_t ALWAYS = 0;
  private:
    Section* _section;
    NameMap<size_t> _groups;
    std::vector<bool> _dynamic_branch;
  public:
    BindingTimeGroups(Section* section):
        _section(section),
        _groups(section),
        _dynamic_branch(section->block_count(), false) {
      
      assert(_section->ordering() >= BlockOrdering::Dominator);

      for (Block* block : *section) {
        for (Arg* arg : block->args()) {
          _groups[arg] = ALWAYS;
        }
      }

      bool changed;
      do {
        changed = false;
        for (Block* block : *section) {
          for (Inst* inst : *block) {
            if (dynmatch(PromoteInst, promote, inst)) {
              _groups[inst] = ALWAYS;
            } else if (dynmatch(AssumeConstInst, assume_const, inst)) {
              _groups[inst] = ALWAYS;
            } else if (dynmatch(LoadInst, load, inst)) {
              if (load->flags().has(LoadFlags::Pure)) {
                _groups[inst] = at(load->ptr());
              } else {
                _groups[inst] = inst->name() + 1;
              }
            } else if (inst->has_side_effect() || inst->is_terminator() ||
                       dynamic_cast<AllocaInst*>(inst) ||
                       dynamic_cast<CondLoadInst*>(inst)) {
              _groups[inst] = inst->name() + 1;
            } else {
              size_t group = ALWAYS;
              for (Value* arg : inst->args()) {
                size_t arg_group = at(arg);
                if (arg_group != ALWAYS && arg_group != group) {
                  if (group == ALWAYS) {
                    group = arg_group;
                  } else {
                    group = inst->name() + 1;
                  }
                }
              }

              // Instructions for which we implement short-circuiting
              // inside the generating extension may be const even though
              // not all arguments are const. This means they need to be
              // in a separate group.
              if (dynamic_cast<AndInst*>(inst) ||
                  dynamic_cast<OrInst*>(inst) ||
                  dynamic_cast<SelectInst*>(inst)) {
                if (group != ALWAYS) {
                  group = inst->name() + 1;
                }
              }

              _groups[inst] = group;
            }
          }

          bool dynamic_branch = _dynamic_branch[block->name()];
          if (dynmatch(BranchInst, branch, block->terminator())) {
            if (!is_static(branch->cond())) {
              dynamic_branch = true;
            }
          } else if (dynmatch(JumpInst, jump, block->terminator())) {
            for (Arg* arg : jump->block()->args()) {
              if (is_static(arg) && (!is_static(jump->arg(arg->index())) || dynamic_branch)) {
                _groups[arg] = arg->name() + 1;
                changed = true;
              }
            }
          }
          if (dynamic_branch) {
            for (Block* succ : block->successors()) {
              if (!_dynamic_branch[succ->name()]) {
                _dynamic_branch[succ->name()] = true;
                changed = true;
              }
            }
          }
        }
      } while (changed && _section->ordering() < BlockOrdering::Topological);
    }

    size_t at(Value* value) const {
      if (dynamic_cast<Const*>(value) || dynamic_cast<Intrinsic*>(value) ||
          dynamic_cast<Poison*>(value) || dynamic_cast<Symbol*>(value)) {
        return ALWAYS;
      } else if (value->is_named()) {
        return _groups.at((NamedValue*) value);
      } else {
        assert(false); // Unreachable
        return 0;
      }
    }

    bool is_static(Value* value) const {
      return at(value) == ALWAYS;
    }

    size_t count_static() const {
      size_t count = 0;
      for (size_t name = 0; name < _section->name_count(); name++) {
        if (_groups.at_name(name) == ALWAYS) {
          count++;
        }
      }
      return count;
    }

    void write(std::ostream& stream) {
      InfoWriter info_writer([&](std::ostream& stream, Inst* inst) {
        size_t group = _groups.at(inst);
        if (group == ALWAYS) {
          stream << "always";
        } else {
          stream << group;
        }
      });
      _section->write(stream, &info_writer);
    }
  };

  class Incoming {
  private:
    Section* _section;
    BlockMap<std::vector<Block*>> _incoming;

    static size_t block_count(Section* section) {
      section->autoname();
      return section->block_count();
    }
  public:
    Incoming(Section* section): _section(section), _incoming(block_count(section)) {
      for (Block* block : *section) {
        for (Block* successor : block->successors()) {
          std::vector<Block*>& predecessors = _incoming[successor];
          if (predecessors.empty() || predecessors.back() != block) {
            predecessors.push_back(block);
          }
        }
      }
    }

    Section* section() const { return _section; }
    const std::vector<Block*>& at(Block* block) const { return _incoming[block]; }
  };

  template <class Self>
  class DominatorTreeBase: public lwir::DominatorTreeBase<Self, Block, BlockMap> {
  private:
    size_t _block_count;
  protected:
    DominatorTreeBase(size_t block_count): lwir::DominatorTreeBase<Self, Block, BlockMap>(block_count), _block_count(block_count) {}
  public:
    class Children {
    private:
      Self& _domtree;
      BlockMap<size_t> _start;
      BlockMap<Block*> _children;
      size_t _count = 0;
    public:
      Children(Self& domtree): _domtree(domtree) {
        _start.init_size(domtree._block_count);
        _children.init_size(domtree._block_count);

        for (Block* block : *domtree.section()) {
          Block* idom = domtree.idom(block);
          if (idom) {
            _start[idom]++;
          }
        }

        BlockMap<size_t> end(domtree._block_count);
        size_t offset = 0;
        for (size_t name = 0; name < _start.size(); name++) {
          size_t count = _start.at_name(name);
          _start.at_name(name) = offset;
          end.at_name(name) = offset;
          offset += count;
        }
        _count = offset;

        for (Block* block : *domtree.section()) {
          Block* idom = domtree.idom(block);
          if (idom) {
            _children.at_name(end[idom]++) = block;
          }
        }
      }

      Self& domtree() const { return _domtree; }

      lwir::Span<Block*> at(Block* block) {
        size_t start = _start[block];
        size_t end = (block->name() + 1 >= _start.size()) ? _count : _start.at_name(block->name() + 1);
        return lwir::Span<Block*>(start == end ? nullptr : &_children.at_name(start), end - start);
      }

      enum class Event { Open, Close };

      class iterator {
      private:
        Children* _children = nullptr;
        std::vector<std::pair<Event, Block*>> _stack;
      public:
        iterator() {}

        iterator(Children* children, Block* root): _children(children) {
          _stack.push_back({Event::Open, root});
        }

        std::pair<Event, Block*> operator*() const { return _stack.back(); }

        iterator& operator++() {
          if (_stack.empty()) {
            return *this;
          }

          auto [event, block] = _stack.back();
          _stack.pop_back();

          if (event == Event::Open) {
            _stack.push_back({Event::Close, block});
            lwir::Span<Block*> children = _children->at(block);
            for (size_t it = children.size(); it-- > 0; ) {
              _stack.push_back({Event::Open, children[it]});
            }
          }

          return *this;
        }

        bool operator==(const iterator& other) const { return _stack == other._stack; }
        bool operator!=(const iterator& other) const { return !(*this == other); }
      };

      iterator begin() { return iterator(this, _domtree.root()); }
      iterator end() { return iterator(); }
    };

    Children children() { return Children(*static_cast<Self*>(this)); }

    void write_dot(std::ostream& stream) {
      stream << "digraph {\n";
      for (Block* block : static_cast<Self*>(this)->blocks()) {
        stream << "  b" << block->name() << " [shape=box";
        if (block->terminator() && dynamic_cast<ExitInst*>(block->terminator())) {
          stream << ", peripheries=2";
        }
        stream << "];\n";
      }
      for (Block* block : static_cast<Self*>(this)->blocks()) {
        if (this->idom(block)) {
          stream << "  b" << this->idom(block)->name() << " -> b" << block->name() << ";\n";
        }
      }
      stream << "}\n";
    }

    void save_dot(const std::string& path) {
      std::ofstream file(path);
      if (!file) {
        throw_error(std::runtime_error, "Failed to open file for writing: " << path);
      }
      write_dot(file);
    }
  };

  class DominatorTree: public DominatorTreeBase<DominatorTree> {
  private:
    Section* _section;

    static size_t block_count(Section* section) {
      section->autoname();
      return section->block_count();
    }
  public:
    std::vector<Block*> successors(Block* block) {
      return block->successors();
    }

    std::vector<Block*> blocks() {
      std::vector<Block*> result;
      for (Block* block : *_section) {
        result.push_back(block);
      }
      return result;
    }

    DominatorTree(Section* section):
        DominatorTreeBase<DominatorTree>(block_count(section)),
        _section(section) {
      build(section->entry());
    }

    Section* section() const { return _section; }
    Block* root() const { return _section->entry(); }


    Block* common_dominator(Block* a, Block* b) {
      assert(_section->ordering() >= BlockOrdering::Dominator);
      while (a != b) {
        if (a->name() > b->name()) {
          a = idom(a);
        } else {
          b = idom(b);
        }
      }
      return a;
    }
  };

  class JumpThreading: public Pass<JumpThreading> {
  private:
    Incoming _incoming;
    DominatorTree _dom;

    std::optional<bool> known_outcome(Block* from, Block* to, Value* cond) {
      bool is_queried_edge = true;
      while (from) {
        dynmatch(BranchInst, branch, from->terminator());
        if (branch && branch->cond() == cond && branch->true_block() != branch->false_block()) {
          const std::vector<Block*>& preds = _incoming.at(to);
          if (is_queried_edge || std::all_of(preds.begin(), preds.end(), [&](Block* pred) {
            return pred == from || _dom.dominates(to, pred);
          })) {
            return to == branch->true_block();
          }
        }
        to = from;
        from = _dom.idom(to);
        is_queried_edge = false;
      }
      return {};
    }

    Block* thread(Block* from, Block* to) {
      Block* target = to;
      while (true) {
        dynmatch(BranchInst, branch, *target->begin());
        const std::vector<Block*>& preds = _incoming.at(target);
        if (!branch || !target->args().empty() ||
            std::any_of(preds.begin(), preds.end(), [&](Block* pred) {
              return pred->name() >= target->name();
            })) {
          return target;
        }
        std::optional<bool> outcome = known_outcome(from, to, branch->cond());
        if (!outcome) {
          return target;
        }
        if (*outcome) {
          target = branch->true_block();
        } else {
          target = branch->false_block();
        }
      }
    }

  public:
    JumpThreading(Section* section):
        Pass(section), _incoming(section), _dom(section) {
      BlockOrdering ordering = section->ordering();
      assert(ordering >= BlockOrdering::Dominator);

      bool changed = false;
      for (Block* block : section->rev_range()) {
        if (dynmatch(BranchInst, branch, block->terminator())) {
          Block* true_block = thread(block, branch->true_block());
          Block* false_block = thread(block, branch->false_block());
          changed |= true_block != branch->true_block() || false_block != branch->false_block();
          branch->set_true_block(true_block);
          branch->set_false_block(false_block);
        } else if (dynmatch(JumpInst, jump, block->terminator())) {
          Block* target = thread(block, jump->block());
          changed |= target != jump->block();
          jump->set_block(target);
        }
      }

      if (changed) {
        section->set_ordering(BlockOrdering::None);
        section->order_blocks(ordering);
      }
    }
  };

  class PostDominatorTree: public DominatorTreeBase<PostDominatorTree> {
  public:
    enum class Mode { Default, Exit };
  private:
    Incoming& _incoming;
    Block _virtual_exit;
    std::vector<Block*> _exits;
    BlockMap<size_t> _depth;

    static size_t block_count(Section* section) {
      section->autoname();
      return section->block_count() + 1;
    }
  public:
    std::vector<Block*> successors(Block* block) {
      if (block == &_virtual_exit) {
        return _exits;
      }
      return _incoming.at(block);
    }

    std::vector<Block*> blocks() {
      std::vector<Block*> result;
      result.reserve(section()->block_count() + 1);
      for (Block* block : *section()) {
        result.push_back(block);
      }
      result.push_back(&_virtual_exit);
      return result;
    }

    PostDominatorTree(Incoming& incoming, Mode mode = Mode::Default):
        DominatorTreeBase<PostDominatorTree>(block_count(incoming.section())),
        _incoming(incoming),
        _depth(incoming.section()->block_count() + 1) {
      
      _virtual_exit.set_name(section()->block_count());
      for (Block* block : *section()) {
        if (block->successors().empty()) {
          if (mode == Mode::Exit && !dynamic_cast<ExitInst*>(block->terminator())) {
            continue;
          }
          _exits.push_back(block);
        }
      }
      build(&_virtual_exit);

      for (Block* block : order()) {
        if (block == &_virtual_exit) {
          _depth[block] = 0;
        } else if (Block* parent = idom(block)) {
          _depth[block] = _depth[parent] + 1;
        }
      }
    }

    Section* section() const { return _incoming.section(); }
    Incoming& incoming() const { return _incoming; }
    Block* virtual_exit() { return &_virtual_exit; }
    Block* root() { return virtual_exit(); }
    const std::vector<Block*>& exits() const { return _exits; }

    Block* common_dominator(Block* a, Block* b) {
      if (!a || !b || (a != root() && !idom(a)) || (b != root() && !idom(b))) {
        return nullptr;
      }
      while (a != b) {
        if (_depth[a] > _depth[b]) {
          a = idom(a);
        } else {
          b = idom(b);
        }
      }
      return a;
    }
  };

  class BranchRegion {
  private:
    Block* _entry = nullptr;
    Block* _exit = nullptr;
  public:
    BranchRegion(Block* entry, Block* exit): _entry(entry), _exit(exit) {}
    
    Block* entry() const { return _entry; }
    Block* exit() const { return _exit; }
    BranchInst* branch() const { return dynamic_cast<BranchInst*>(_entry->terminator()); }

    static Block* find_exit(Block* branch, DominatorTree& dom, PostDominatorTree& postdom) {
      dynmatch(BranchInst, branch_inst, branch->terminator());
      if (!branch_inst) {
        return nullptr;
      }
      Block* exit = postdom.common_dominator(branch_inst->true_block(), branch_inst->false_block());
      if (exit && exit != postdom.virtual_exit() && dom.idom(exit) == branch) {
        return exit;
      }
      return nullptr;
    }

    static std::optional<BranchRegion> find(Block* block, DominatorTree& dom, PostDominatorTree& postdom) {
      if (Block* exit = find_exit(block, dom, postdom)) {
        return BranchRegion(block, exit);
      }
      return std::nullopt;
    }


    std::set<Block*> blocks() const {
      std::deque<Block*> open;
      std::set<Block*> closed;
      #define insert(block) \
        if (closed.find(block) == closed.end() && block != _exit) { \
          open.push_back(block); \
          closed.insert(block); \
        }

      insert(branch()->true_block());
      insert(branch()->false_block());

      while (!open.empty()) {
        Block* block = open.front();
        open.pop_front();
        
        for (Block* succ : block->successors()) {
          insert(succ);
        }
      }

      #undef insert

      return closed;
    }

    std::unordered_set<AliasingGroup> find_aliasing() const {
      return metajit::find_aliasing(blocks());
    }
  };

  class CodeSinking: public Pass<CodeSinking> {
  private:
    Section* _section;
    DominatorTree _dom;
    Incoming _incoming;
    PostDominatorTree _postdom;

    BlockMap<std::optional<BranchRegion>> _regions;
    BlockMap<bool> _in_loop;
    BlockMap<size_t> _dom_start;
    BlockMap<size_t> _dom_end;
    NameMap<Block*> _parents;
    BlockMap<Block*> _sunk_to;
    Uses _uses;
    bool _requires_reorder = false;

    void find_dominator_ranges() {
      size_t next = 1;
      DominatorTree::Children children = _dom.children();
      for (auto [event, block] : children) {
        if (event == DominatorTree::Children::Event::Open) {
          _dom_start[block] = next++;
        } else {
          _dom_end[block] = next;
        }
      }
    }

    bool dominates(Block* dominator, Block* dominated) {
      if (dominator->name() == dominated->name() || _dom_start[dominated] == 0) {
        return dominator == dominated;
      }
      return _dom_start[dominator] <= _dom_start[dominated] &&
             _dom_start[dominated] < _dom_end[dominator];
    }

  public:
    static bool can_sink(Inst* inst) {
      return !inst->has_side_effect() && !inst->is_terminator() &&
             !dynamic_cast<LoadInst*>(inst) &&
             !dynamic_cast<CondLoadInst*>(inst) &&
             !dynamic_cast<AllocaInst*>(inst) &&
             !dynamic_cast<CallInst*>(inst) &&
             !dynamic_cast<FreezeInst*>(inst) &&
             !dynamic_cast<PromoteInst*>(inst) &&
             !dynamic_cast<AssumeConstInst*>(inst) &&
             !dynamic_cast<CommentInst*>(inst) &&
             !dynamic_cast<MetadataInst*>(inst);
    }
  private:
    void find_parents() {
      for (Block* block : *_section) {
        for (Arg* arg : block->args()) {
          _parents[arg] = block;
        }
        for (Inst* inst : *block) {
          _parents[inst] = block;
        }
      }
    }

    void find_loops() {
      std::vector<int64_t> loop_ranges(_section->block_count() + 1, 0);
      for (Block* block : *_section) {
        for (Block* successor : block->successors()) {
          if (successor->name() <= block->name()) {
            loop_ranges[successor->name()]++;
            loop_ranges[block->name() + 1]--;
          }
        }
      }
      int64_t active_ranges = 0;
      for (Block* block : *_section) {
        active_ranges += loop_ranges[block->name()];
        _in_loop[block] = active_ranges != 0;
      }
    }

    Block* common_dominator(Block* a, Block* b) {
      Block* common = _dom.common_dominator(a, b);
      while (_sunk_to[a] != _sunk_to[common] || _sunk_to[b] != _sunk_to[common]) {
        if (_sunk_to[a] != _sunk_to[common]) {
          a = _sunk_to[a];
        } else {
          b = _sunk_to[b];
        }
        common = _dom.common_dominator(a, b);
      }
      return common;
    }

    Block* find_target(NamedValue* value) {
      Block* target = nullptr;
      for (const Uses::Use& use : _uses.at(value)) {
        Block* user = _parents[use.inst];
        if (user != _section->entry() && !_dom.idom(user)) {
          target = _parents[value];
          break;
        }
        target = target ? common_dominator(target, user) : user;
      }
      assert(_dom.dominates(_parents[value], target));
      while (target != _parents[value] && _in_loop[target]) {
        target = _dom.idom(target);
      }
      return target;
    }

    Block* find_target(const lwir::Span<Arg*>& args) {
      Block* target = nullptr;
      for (Arg* arg : args) {
        if (!_uses.at(arg).empty()) {
          Block* user = find_target(arg);
          target = target ? common_dominator(target, user) : user;
        }
      }
      return target;
    }

    void sink_branch(Block* exit) {
      const std::optional<BranchRegion>& region = _regions[exit];
      if (!region.has_value() || _in_loop[region->entry()]) {
        return;
      }
      Block* entry = region->entry();
      Block* target = find_target(exit->args());
      if (!target || target == exit) {
        return;
      }
      auto blocks = region->blocks();
      for (Block* block : blocks) {
        if (_in_loop[block]) {
          return;
        }
        for (Inst* inst : *block) {
          if (inst->has_side_effect() || is_lifetime_marker(inst)) {
            return;
          }
        }
      }
      std::unordered_set<AliasingGroup> groups = find_aliasing(blocks);
      for (Block* block : *_section) {
        if (dominates(exit, block) && !dominates(target, block)) {
          if (block->name() == target->name()) {
            return;
          }
          for (Inst* inst : *block) {
            if (inst->is_volatile() || is_lifetime_marker(inst)) {
              return;
            }
            dynmatch(CallInst, call, inst);
            if (dynamic_cast<StoreInst*>(inst) || dynamic_cast<CondStoreInst*>(inst) ||
                (call && !call->flags().has(CallFlags::Pure))) {
              if (could_alias(*inst->maybe_aliasing(), groups)) {
                return;
              }
            }
          }
        }
      }
      Builder builder(_section);
      Block* continuation = builder.build_block_after(target, exit->args());
      continuation->set_name(target->name());
      Inst* first = *target->begin();
      Inst* last = target->terminator();
      target->remove(first, last);
      continuation->add(first, last);
      for (Block* block : blocks) {
        _sunk_to[block] = target;
      }
      blocks.insert(entry);
      const std::map<Block*, Block*> substs = {{exit, continuation}};
      for (Block* block : blocks) {
        block->terminator()->substitute_blocks(substs);
      }
      exit->set_args({});
      for (Arg* arg : continuation->args()) {
        _parents[arg] = target;
      }
      BranchInst* branch = region->branch();
      entry->remove(branch);
      target->add(branch);
      _parents[branch] = target;
      builder.move_to_end(entry);
      builder.build_jump(exit);
      _requires_reorder = true;
    }

  public:
    CodeSinking(Section* section):
        Pass(section),
        _section(section),
        _dom(section),
        _incoming(section),
        _postdom(_incoming),
        _regions(section),
        _in_loop(section),
        _dom_start(section),
        _dom_end(section),
        _parents(section),
        _sunk_to(section),
        _uses(section) {
      
      assert(section->ordering() >= BlockOrdering::Dominator);
      
      find_dominator_ranges();
      find_parents();
      find_loops();
      for (Block* block : *section) {
        if (auto region = BranchRegion::find(block, _dom, _postdom)) {
          _regions[region->exit()] = region;
        }
      }

      for (Block* block : section->rev_range()) {
        if (block != section->entry() && !_dom.idom(block)) {
          continue;
        }
        for (auto inst_it = block->rbegin(); inst_it != block->rend(); ) {
          Inst* inst = *inst_it;
          inst_it++;
          if (!can_sink(inst) || _uses.at(inst).empty()) {
            continue;
          }
          Block* target = find_target(inst);
          if (target != block) {
            block->remove(inst);
            target->insert_before(*target->begin(), inst);
            _parents[inst] = target;
          }
        }
        sink_branch(block);
      }
      if (_requires_reorder) {
        section->set_ordering(BlockOrdering::None);
        section->order_blocks();
      }
    }
  };

  class CommonSubexprElim: public Pass<CommonSubexprElim> {
  private:
    struct Lookup {
      Value* value = nullptr;

      Lookup(Value* _value): value(_value) {}

      bool operator==(const Lookup& other) const {
        if (value->equals(other.value)) {
          return true;
        }
        if (typeid(*value) != typeid(*other.value)) {
          return false;
        }
        Inst* inst = dynamic_cast<Inst*>(value);
        if (inst && inst->is_commutative()) {
          Inst* other_inst = (Inst*) other.value;
          return inst->arg(0) == other_inst->arg(1) &&
                 inst->arg(1) == other_inst->arg(0);
        }
        return false;
      }
    };

    struct LookupHash {
      size_t operator()(const Lookup& lookup) const {
        return lookup.value->hash();
      }
    };

    using Canon = std::unordered_set<Lookup, LookupHash>;

    struct CanonUndo {
      Lookup lookup;
      bool inserted;
    };

    Canon _canon;
    std::vector<CanonUndo> _undo;
    std::unordered_map<AliasingGroup, std::vector<LoadInst*>> _valid_loads;

    void canon_erase(const Lookup& lookup) {
      Canon::iterator entry = _canon.find(lookup);
      assert(entry != _canon.end());
      if (entry != _canon.end()) {
        _undo.push_back({*entry, false});
        _canon.erase(entry);
      }
    }

    void invalidate_loads(AliasingGroup group) {
      if (auto entry = _valid_loads.find(group); entry != _valid_loads.end()) {
        for (LoadInst* load : entry->second) {
          canon_erase(Lookup(load));
        }
        _valid_loads.erase(entry);
      }
    }

    void invalidate_all_loads() {
      for (auto& [group, loads] : _valid_loads) {
        for (LoadInst* load : loads) {
          canon_erase(Lookup(load));
        }
      }
      _valid_loads.clear();
    }
  public:
    CommonSubexprElim(Section* section): Pass(section) {
      DominatorTree domtree(section);
      DominatorTree::Children children = domtree.children();

      using Substitutions = std::unordered_map<Value*, Value*>;
      using LastStores = std::unordered_map<AliasingGroup, StoreInst*>;
      Substitutions substs;
      std::unordered_map<Lookup, Const*, LookupHash> consts;

      std::vector<size_t> marks;

      for (auto [event, block] : children) {
        if (event == DominatorTree::Children::Event::Close) {
          size_t mark = marks.back();
          marks.pop_back();
          while (_undo.size() > mark) {
            CanonUndo entry = _undo.back();
            _undo.pop_back();
            if (entry.inserted) {
              _canon.erase(entry.lookup);
            } else {
              _canon.insert(entry.lookup);
            }
          }
          continue;
        }

        marks.push_back(_undo.size());
        LastStores last_stores;

        for (auto inst_it = block->begin(); inst_it != block->end(); ) {
          Inst* inst = *inst_it;

          for (size_t it = 0; it < inst->arg_count(); it++) {
            Value* arg = inst->arg(it);
            if (Substitutions::const_iterator replacement = substs.find(arg);
                replacement != substs.end()) {
              inst->set_arg(it, replacement->second);
            } else if (dynmatch(Const, constant, arg)) {
              auto [entry, inserted] = consts.try_emplace(Lookup(constant), constant);
              if (!inserted) {
                inst->set_arg(it, entry->second);
                substs[constant] = entry->second;
              }
            }
          }

          dynmatch(StoreInst, store, inst);
          dynmatch(CallInst, call, inst);
          dynmatch(CondStoreInst, cond_store, inst);
          if ((store && store->aliasing() == 0) || (call && call->has_side_effect() && call->aliasing() == 0) ||
              (cond_store && cond_store->aliasing() == 0) || is_lifetime_marker(inst)) {
            invalidate_all_loads();
            last_stores.clear();
            if (store) {
              last_stores[0] = store;
            }
          } else if (store) {
            last_stores.erase(0);
            last_stores[store->aliasing()] = store;
            invalidate_loads(0);
            std::vector<LoadInst*>& loads = _valid_loads[store->aliasing()];
            std::vector<LoadInst*> remaining_loads;
            for (LoadInst* load : loads) {
              if (could_alias(load, store)) {
                canon_erase(Lookup(load));
              } else {
                remaining_loads.push_back(load);
              }
            }
            loads = std::move(remaining_loads);
          } else if (call && call->has_side_effect()) {
            last_stores.erase(0);
            last_stores.erase(call->aliasing());
            invalidate_loads(0);
            invalidate_loads(call->aliasing());
          } else if (cond_store) {
            last_stores.erase(0);
            last_stores.erase(cond_store->aliasing());
            invalidate_loads(0);
            invalidate_loads(cond_store->aliasing());
          } else if (dynmatch(LoadInst, load, inst)) {
            if (LastStores::const_iterator last_store = last_stores.find(load->aliasing());
                last_store != last_stores.end() && !load->is_volatile()) {
              StoreInst* store = last_store->second;
              if (load->type() == store->value()->type() &&
                  (load->aliasing() < 0 ||
                   (load->ptr() == store->ptr() && load->offset() == store->offset()))) {
                substs[load] = store->value();
                inst_it = inst_it.erase();
                continue;
              }
            }
          }

          if (inst->has_side_effect() ||
              inst->is_terminator() ||
              dynamic_cast<CondLoadInst*>(inst) ||
              dynamic_cast<CommentInst*>(inst) ||
              dynamic_cast<MetadataInst*>(inst) ||
              dynamic_cast<AllocaInst*>(inst)) {
            inst_it++;
            continue;
          }

          auto [entry, inserted] = _canon.insert(Lookup(inst));
          if (inserted) {
            _undo.push_back({*entry, true});
            if (dynmatch(LoadInst, load, inst)) {
              if (!load->flags().has(LoadFlags::Pure)) {
                _valid_loads[load->aliasing()].push_back(load);
              }
            }
            inst_it++;
          } else {
            substs[inst] = entry->value;
            inst_it = inst_it.erase();
          }
        }

        invalidate_all_loads();
      }
    }
  };

  class OrderBlocks: public Pass<OrderBlocks> {
  private:
    Section* _section;
    DominatorTree _dt;
    std::vector<Block*> _ordered;
    std::unordered_set<Block*> _visited;
    bool _seen_loop = false;
    bool _seen_irreducible_cycle = false;

    // Dominator ordering: pre-order traversal of dominator tree
    void traverse_dominator_tree(Block* block, std::vector<std::vector<Block*>>& dom_children) {
      _ordered.push_back(block);
      for (Block* child : dom_children[block->name()]) {
        traverse_dominator_tree(child, dom_children);
      }
    }

    void order_dominator() {
      std::vector<std::vector<Block*>> dom_children(_section->block_count());
      for (Block* block : *_section) {
        Block* idom = _dt.idom(block);
        if (idom) {
          dom_children[idom->name()].push_back(block);
        }
      }

      traverse_dominator_tree(_section->entry(), dom_children);
    }

    // Natural ordering: topological sort ignoring backedges
    void dfs_natural(Block* block) {
      struct Frame {
        Block* block;
        std::vector<Block*> successors;
      };
      std::vector<Frame> stack;
      std::vector<bool> finished(_section->block_count(), false);
      _visited.insert(block);
      stack.push_back({block, block->successors()});
      while (!stack.empty()) {
        Frame& frame = stack.back();
        if (frame.successors.empty()) {
          finished[frame.block->name()] = true;
          _ordered.push_back(frame.block);
          stack.pop_back();
        } else {
          Block* succ = frame.successors.back();
          frame.successors.pop_back();
          if (_visited.insert(succ).second) {
            stack.push_back({succ, succ->successors()});
          } else if (_dt.dominates(succ, frame.block)) {
            _seen_loop = true;
          } else if (!finished[succ->name()]) {
            _seen_irreducible_cycle = true;
          }
        }
      }
    }

    void order_natural() {
      dfs_natural(_section->entry());
      // reverse for topological order
      std::reverse(_ordered.begin(), _ordered.end());
    }

  public:
    OrderBlocks(Section* section, BlockOrdering target_ordering = BlockOrdering::Natural):
        Pass(section),
        _section(section),
        _dt(section) {

      assert(target_ordering >= BlockOrdering::Dominator);

      if (target_ordering == BlockOrdering::Dominator) {
        order_dominator();
      } else {
        // Natural or Topological both use natural ordering
        order_natural();
      }

      std::vector<Block*> all_blocks;
      for (Block* block : *_section) {
        all_blocks.push_back(block);
      }
      for (Block* block : all_blocks) {
        _section->remove(block);
      }

      for (Block* block : _ordered) {
        _section->add(block);
      }

      if (target_ordering == BlockOrdering::Dominator || _seen_irreducible_cycle) {
        _section->set_ordering(BlockOrdering::Dominator);
      } else if (_seen_loop) {
        _section->set_ordering(BlockOrdering::Natural);
      } else {
        // a Natural block ordering where we don't see a loop is Topological
        _section->set_ordering(BlockOrdering::Topological);
      }

      if (_section->ordering() < target_ordering) {
        throw_error(std::runtime_error, "requested " << target_ordering << " order but section is only " << _section->ordering());
      }
    }
  };

  void Section::order_blocks(BlockOrdering target_ordering) {
    if (_ordering < target_ordering) {
      OrderBlocks::run(this, target_ordering);
    }
  }

  bool Section::verify(std::ostream& errors) {
    DominatorTree dt(this);
    std::unordered_map<Value*, Block*> defined;
    for (Block* block : *this) {
      Block* idom = dt.idom(block);
      if (_ordering >= BlockOrdering::Dominator) {
        if (idom && idom != block && idom->name() >= block->name()) {
          errors << "Block ";
          block->write_arg(errors);
          errors << " appears before its immediate dominator ";
          idom->write_arg(errors);
          errors << "\n";
          return true;
        }

        if (_ordering >= BlockOrdering::Natural) {
          for (Block* succ : block->successors()) {
            bool is_backedge = dt.dominates(succ, block);
            if (!is_backedge && block->name() >= succ->name()) {
              errors << "Block ";
              block->write_arg(errors);
              errors << " appears after its successor ";
              succ->write_arg(errors);
              errors << " but it's not a backedge (violates Natural/Topological ordering)\n";
              return true;
            } else if (is_backedge && _ordering >= BlockOrdering::Topological) {
              errors << "Backedge exists from ";
              block->write_arg(errors);
              errors << " to ";
              succ->write_arg(errors);
              errors << " but the ordering claims to be Topological\n";
              return true;
            }
          }
        }
      }

      for (Arg* arg : block->args()) {
        defined.emplace(arg, block);
      }

      bool seen_terminator = false;
      for (Inst* inst : *block) {
        if (seen_terminator) {
          errors << "Block ";
          block->write_arg(errors);
          errors << " has instruction after terminator: ";
          inst->write_arg(errors);
          errors << "\n";
          return true;
        }

        for (size_t arg_index = 0; arg_index < inst->arg_count(); arg_index++) {
          Value* arg = inst->arg(arg_index);
          if (arg == nullptr) {
            errors << "Instruction ";
            inst->write_arg(errors);
            errors << " has null argument\n";
            return true;
          }

          if (dynamic_cast<Intrinsic*>(arg) &&
              (!dynamic_cast<CallInst*>(inst) || arg_index != 0)) {
            errors << "Intrinsic can only be used as a call callee\n";
            return true;
          }

          if (!arg->is_named()) {
            continue;
          }
          auto def = defined.find(arg);
          if (def == defined.end()) {
            errors << "Instruction ";
            inst->write_arg(errors);
            errors << " uses undefined value ";
            arg->write_arg(errors);
            errors << "\n";
            return true;
          }
          if (idom && !dt.dominates(def->second, block)) {
            errors << "Definition of ";
            arg->write_arg(errors);
            errors << " does not dominate instruction ";
            inst->write_arg(errors);
            errors << "\n";
            return true;
          }
        }

        if (dynmatch(CallInst, call, inst)) {
          if (dynmatch(Intrinsic, intrinsic, call->callee())) {
            if (call->call_conv() != intrinsic->call_conv()) {
              errors << "Intrinsic " << intrinsic->name() << " expects calling convention "
                     << intrinsic->call_conv() << ", got " << call->call_conv() << "\n";
              return true;
            }
            if (call->type() != intrinsic->ret()) {
              errors << "Intrinsic " << intrinsic->name() << " expects return type "
                     << intrinsic->ret() << ", got " << call->type() << "\n";
              return true;
            }
            size_t actual_args = call->arg_count() - 1;
            size_t fixed_args = intrinsic->args().size();
            if (actual_args < fixed_args || (!intrinsic->variadic() && actual_args > fixed_args)) {
              errors << "Intrinsic " << intrinsic->name() << " expects ";
              if (intrinsic->variadic()) {
                errors << "at least ";
              }
              errors << fixed_args << " arguments, got " << actual_args << "\n";
              return true;
            }
            for (size_t it = fixed_args; it < actual_args; it++) {
              if (call->arg(it + 1)->type() == Type::Void) {
                errors << "Intrinsic " << intrinsic->name() << " has void argument " << it << "\n";
                return true;
              }
            }
            for (size_t it = 0; it < intrinsic->args().size(); it++) {
              if (call->arg(it + 1)->type() != intrinsic->args()[it]) {
                errors << "Intrinsic " << intrinsic->name() << " argument " << it
                       << " expects type " << intrinsic->args()[it]
                       << ", got " << call->arg(it + 1)->type() << "\n";
                return true;
              }
            }
            if ((uint32_t) call->flags() != CallFlags::None) {
              errors << "Intrinsic call requires empty flags\n";
              return true;
            }
          }
          if (call->flags().has(CallFlags::MustTail)) {
            if (call->call_conv() != CallConv::PreserveNone) {
              errors << "MustTail call requires PreserveNone calling convention\n";
              return true;
            }
            if (call->type() != Type::Void) {
              errors << "MustTail call requires a void return type\n";
              return true;
            }
            if (!dynamic_cast<ExitInst*>(call->next())) {
              errors << "MustTail call must be immediately followed by Exit\n";
              return true;
            }
          }
        }

        if (inst->is_terminator()) {
          seen_terminator = true;
        }

        defined.emplace(inst, block);
      }

      if (!block->terminator()) {
        errors << "Block ";
        block->write_arg(errors);
        errors << " has no terminator\n";
        return true;
      }

      if (dynmatch(JumpInst, jump, block->terminator())) {
        if (jump->args().size() != jump->block()->args().size()) {
          errors << "Block ";
          block->write_arg(errors);
          errors << " jumps to block ";
          jump->block()->write_arg(errors);
          errors << " which requires ";
          errors << jump->block()->args().size();
          errors << " arguments, but ";
          errors << jump->args().size();
          errors << " were provided\n";
          return true;
        }

        for (Arg* arg : jump->block()->args()) {
          if (arg->type() != jump->arg(arg->index())->type()) {
            errors << "Block ";
            block->write_arg(errors);
            errors << " jumps to block ";
            jump->block()->write_arg(errors);
            errors << " with formal argument ";
            arg->write_arg(errors);
            errors << " of type ";
            errors << arg->type();
            errors << ", but provided argument ";
            jump->arg(arg->index())->write_arg(errors);
            errors << " has type ";
            errors << jump->arg(arg->index())->type();
            errors << "\n";
            return true;
          }
        }
      } else {
        for (Block* succ : block->successors()) {
          if (succ->args().size() != 0) {
            errors << "Block ";
            block->write_arg(errors);
            errors << " jumps to block ";
            succ->write_arg(errors);
            errors << " which requires ";
            errors << succ->args().size();
            errors << " arguments, but none were provided\n";
            return true;
          }
        }
      }
    }
    return false;
  }

  // Verifies that all guards are emitted before any externally visible memory stores
  class VerifySimpleReentry: public Pass<VerifySimpleReentry> {
  public:
    class SimpleReentryViolation: public std::runtime_error {
    public:
      using std::runtime_error::runtime_error;
    };
  private:
  public:
    VerifySimpleReentry(Section* section): Pass(section) {
      assert(section->ordering() >= BlockOrdering::Topological);

      BindingTimeGroups binding_time_groups(section);

      std::vector<bool> memory_written_per_block(section->block_count(), false);
      for (Block* block : *section) {
        bool memory_written = memory_written_per_block[block->name()];
        for (Inst* inst : *block) {
          if (inst->has_side_effect()) {
            memory_written = true;
          } else if (dynmatch(BranchInst, branch, inst)) {
            if (memory_written && !binding_time_groups.is_static(branch->cond())) {
              std::ostringstream stream;
              stream << "Branch condition ";
              branch->cond()->write_arg(stream);
              stream << " may produce a guard after memory write";
              throw_error(SimpleReentryViolation, stream.str());
            }
          } else if (dynmatch(PromoteInst, promote, inst)) {
            if (memory_written && !binding_time_groups.is_static(promote->arg(0))) {
              std::ostringstream stream;
              stream << "Promote instruction ";
              promote->arg(0)->write_arg(stream);
              stream << " may produce a guard after memory write";
              throw_error(SimpleReentryViolation, stream.str());
            }
          }
        }

        if (memory_written) {
          for (Block* succ : block->successors()) {
            memory_written_per_block[succ->name()] = true;
          }
        }
      }
    }
  };


  class Clone: public Pass<Clone> {
  private:
    Section* _section;
    Section* _cloned_section;
    Builder _builder;

    BlockMap<Block*> _blocks;
    NameMap<Value*> _values;

    static Value* clone_arg(Value* value, Builder& builder, const NameMap<Value*>& values) {
      if (value->is_named()) {
        return values.at((NamedValue*) value);
      } else if (dynmatch(Const, constant, value)) {
        return builder.build_const(constant->type(), constant->value());
      } else if (dynmatch(Poison, poison, value)) {
        return builder.build_poison(poison->type());
      } else if (dynmatch(Intrinsic, intrinsic, value)) {
        return intrinsic;
      } else if (dynmatch(Symbol, symbol, value)) {
        return builder.build_symbol(
          symbol->type(),
          std::string(symbol->symbol().data(), symbol->symbol().size())
        );
      } else {
        assert(false);
        return nullptr;
      }
    }
  public:
    Clone(Section* section, Section* cloned_section):
        Pass<Clone>(section),
        _section(section),
        _cloned_section(cloned_section),
        _builder(cloned_section),
        _blocks(section),
        _values(section) {
      
      assert(section->ordering() >= BlockOrdering::Dominator);

      _cloned_section->set_ordering(_section->ordering());

      for (Block* block : *_section) {
        Block* cloned = _builder.build_block(block->args().size());
        for (Arg* arg : block->args()) {
          Arg* cloned_arg = _builder.alloc_arg(arg->type(), arg->index());
          cloned->set_arg(arg->index(), cloned_arg);
          _values[arg] = cloned_arg;
        }
        _blocks[block] = cloned;
      }

      for (Block* block : *_section) {
        _builder.move_to_end(_blocks[block]);

        for (Inst* inst : *block) {
          _values[inst] = clone(inst, _builder, _blocks, _values);
        }
      }
    }

    static Inst* clone(Inst* inst,
                       Builder& builder,
                       const BlockMap<Block*>& blocks,
                       const NameMap<Value*>& values) {
      /* ${clone} */
    }

    Section* section() const { return _section; }
    Section* cloned_section() const { return _cloned_section; }

    Value* at(NamedValue* value) const { return _values.at(value); }
    Block* at(Block* block) const { return _blocks.at(block); }
  };

  inline Value* unwrap_binding(Value* value) {
    while (true) {
      if (dynmatch(PromoteInst, promote, value)) {
        value = promote->arg(0);
      } else if (dynmatch(AssumeConstInst, assume_const, value)) {
        value = assume_const->arg(0);
      } else {
        break;
      }
    }
    return value;
  }

  class MinCut {
  public:
    using NodeId = size_t;
    static constexpr size_t INFINITE = SIZE_MAX;
  private:
    struct Edge {
      NodeId to = 0;
      size_t capacity = 0;

      Edge() {}
      Edge(NodeId _to, size_t _capacity): to(_to), capacity(_capacity) {}
    };

    std::vector<Edge> _edges;
    std::vector<std::vector<size_t>> _outgoing;
    std::vector<size_t> _incoming;
    std::vector<NodeId> _open;

    bool augment(NodeId source, NodeId sink) {
      _incoming.assign(_outgoing.size(), SIZE_MAX);
      _open.assign(1, source);
      while (!_open.empty() && _incoming[sink] == SIZE_MAX) {
        NodeId node = _open.back();
        _open.pop_back();
        for (size_t index : _outgoing[node]) {
          const Edge& edge = _edges[index];
          if (edge.capacity > 0 && edge.to != source && _incoming[edge.to] == SIZE_MAX) {
            _incoming[edge.to] = index;
            _open.push_back(edge.to);
          }
        }
      }

      if (_incoming[sink] == SIZE_MAX) {
        return false;
      }

      size_t flow = INFINITE;
      for (NodeId node = sink; node != source; node = _edges[_incoming[node] ^ 1].to) {
        flow = std::min(flow, _edges[_incoming[node]].capacity);
      }
      for (NodeId node = sink; node != source; node = _edges[_incoming[node] ^ 1].to) {
        _edges[_incoming[node]].capacity -= flow;
        _edges[_incoming[node] ^ 1].capacity += flow;
      }
      return true;
    }

    std::vector<bool> find_sink_side(NodeId sink) const {
      std::vector<bool> sink_side(_outgoing.size(), false);
      sink_side[sink] = true;
      std::vector<NodeId> open = { sink };
      while (!open.empty()) {
        NodeId node = open.back();
        open.pop_back();
        for (size_t index : _outgoing[node]) {
          NodeId from = _edges[index].to;
          if (_edges[index ^ 1].capacity > 0 && !sink_side[from]) {
            sink_side[from] = true;
            open.push_back(from);
          }
        }
      }
      return sink_side;
    }
  public:
    NodeId node() {
      _outgoing.emplace_back();
      return _outgoing.size() - 1;
    }

    void edge(NodeId from, NodeId to, size_t cost) {
      _outgoing[from].push_back(_edges.size());
      _edges.emplace_back(to, cost);
      _outgoing[to].push_back(_edges.size());
      _edges.emplace_back(from, 0);
    }

    std::vector<bool> solve(NodeId source, NodeId sink) {
      while (augment(source, sink)) {}
      return find_sink_side(sink);
    }
  };

  class ReentryClosures {
  public:
    struct Config {
      size_t recompute_budget;

      constexpr Config():
        recompute_budget(128) {}
    };

    struct Capture {
      NamedValue* value = nullptr;
      size_t offset = 0;

      Capture() {}
      Capture(NamedValue* value, size_t offset): value(value), offset(offset) {}
    };

    struct Closure {
      Inst* reuse = nullptr;
      std::vector<NamedValue*> live;
      std::vector<LoadInst*> valid_loads;
      std::vector<Capture> captures;
      uint32_t id = 0;
      size_t size = sizeof(uint32_t);

      void add(NamedValue* value) {
        captures.emplace_back(value, add_record_field(size, value->type()));
      }

      Closure to_cloned(const Clone& clone) const {
        Closure result;
        result.reuse = reuse ? dynamic_cast<Inst*>(clone.at(reuse)) : nullptr;
        for (NamedValue* value : live) {
          result.live.push_back((NamedValue*) clone.at(value));
        }
        for (const Capture& capture : captures) {
          result.captures.emplace_back((NamedValue*) clone.at(capture.value), capture.offset);
        }
        result.id = id;
        result.size = size;
        return result;
      }
    };

    struct Frontier {
      std::vector<NamedValue*> values;

      Frontier to_cloned(const Clone& clone) const {
        Frontier result;
        for (NamedValue* value : values) {
          result.values.push_back((NamedValue*) clone.at(value));
        }
        return result;
      }
    };
  private:
    static constexpr size_t MAX_VALID_LOADS = 64;

    Section* _section;
    BindingTimeGroups* _binding_time_groups;
    Config _config;
    std::unordered_map<Inst*, Closure> _closures;
    std::unordered_map<Block*, Frontier> _frontiers;
    std::unordered_set<NamedValue*> _captured;

    void collect_captured() {
      for (const auto& [inst, closure] : _closures) {
        if (!closure.reuse) {
          for (const Capture& capture : closure.captures) {
            _captured.insert(capture.value);
          }
        }
      }
    }

    void find_reentry_points() {
      _closures.emplace(*_section->entry()->begin(), Closure());
      for (Block* block : *_section) {
        for (Inst* inst : *block) {
          if (dynmatch(BranchInst, branch, inst)) {
            if (!(_binding_time_groups->is_static(branch->cond()))) {
              _closures.emplace(branch, Closure());
            }
          } else if (dynmatch(PromoteInst, promote, inst)) {
            if (!(_binding_time_groups->is_static(promote->arg(0)))) {
              _closures.emplace(promote, Closure());
            }
          }
        }
      }
    }

    void find_closure_reuse() {
      std::vector<std::optional<Inst*>> reusable_reentry_points(_section->block_count(), std::nullopt);
      for (Block* block : *_section) {
        for (Block* succ : block->successors()) {
          if (succ->name() <= block->name()) {
            reusable_reentry_points[succ->name()] = nullptr;
          }
        }
      }

      for (Block* block : *_section) {
        Inst* reuse = reusable_reentry_points[block->name()].value_or(nullptr);
        for (Inst* inst : *block) {
          if (_closures.find(inst) != _closures.end()) {
            if (reuse) {
              _closures[inst].reuse = reuse;
            } else {
              reuse = inst;
            }
          }
          if (inst->has_side_effect() || is_lifetime_marker(inst)) {
            reuse = nullptr;
          }
        }

        for (Block* succ : block->successors()) {
          std::optional<Inst*>& succ_reuse = reusable_reentry_points[succ->name()];
          if (succ_reuse.value_or(reuse) == reuse) {
            succ_reuse = reuse;
          } else {
            succ_reuse = nullptr;
          }
        }
      }
    }

    void populate_closures_and_frontiers() {
      std::vector<std::set<NamedValue*>> live_before_block(_section->block_count());
      bool changed;
      do {
        changed = false;
        for (Block* block : _section->rev_range()) {
          std::set<NamedValue*> live;
          for (Block* succ : block->successors()) {
            for (NamedValue* value : live_before_block[succ->name()]) {
              live.insert(value);
            }
          }

          for (Inst* inst : block->rev_range()) {
            live.erase(inst);
            for (Value* arg : inst->args()) {
              if (arg->is_named()) {
                live.insert((NamedValue*) arg);
              }
            }

            if (_closures.find(inst) != _closures.end()) {
              Closure& closure = _closures.at(inst);
              if (!closure.reuse) {
                closure.live.assign(live.begin(), live.end());
              }
            }
          }

          for (Arg* arg : block->args()) {
            live.erase(arg);
          }

          changed |= live_before_block[block->name()] != live;
          live_before_block[block->name()] = std::move(live);
        }
      } while (changed && _section->ordering() < BlockOrdering::Topological);

      for (auto& [block, frontier] : _frontiers) {
        for (NamedValue* value : live_before_block[block->name()]) {
          frontier.values.push_back(value);
        }
      }
    }

    static void update_valid_loads(Inst* inst, std::vector<LoadInst*>& valid_loads) {
      if (dynmatch(LoadInst, load, inst)) {
        if (!load->flags().has(LoadFlags::Pure) && !load->is_volatile()) {
          valid_loads.push_back(load);
          if (valid_loads.size() > MAX_VALID_LOADS) {
            valid_loads.erase(valid_loads.begin());
          }
        }
      } else if (inst->has_side_effect() || is_lifetime_marker(inst)) {
        dynmatch(StoreInst, store, inst);
        dynmatch(CallInst, call, inst);
        for (auto it = valid_loads.begin(); it != valid_loads.end(); ) {
          LoadInst* load = *it;
          bool clobbered = true;
          if (store) {
            clobbered = could_alias(load, store);
          } else if (call) {
            clobbered = call->aliasing() == 0 ||
                        load->aliasing() == 0 ||
                        load->aliasing() == call->aliasing();
          }
          if (clobbered) {
            it = valid_loads.erase(it);
          } else {
            it++;
          }
        }
      }
    }

    void find_valid_loads() {
      std::vector<std::optional<std::vector<LoadInst*>>> valid_before_block(_section->block_count());
      valid_before_block[_section->entry()->name()].emplace();
      bool changed;
      do {
        changed = false;
        for (Block* block : *_section) {
          if (!valid_before_block[block->name()]) {
            continue;
          }

          std::vector<LoadInst*> valid_loads = *valid_before_block[block->name()];
          for (Inst* inst : *block) {
            if (has(inst)) {
              at(inst).valid_loads = valid_loads;
            }
            update_valid_loads(inst, valid_loads);
          }

          for (Block* succ : block->successors()) {
            std::optional<std::vector<LoadInst*>>& succ_valid = valid_before_block[succ->name()];
            if (succ_valid) {
              for (auto it = succ_valid->begin(); it != succ_valid->end(); ) {
                if (std::find(valid_loads.begin(), valid_loads.end(), *it) == valid_loads.end()) {
                  it = succ_valid->erase(it);
                  changed = true;
                } else {
                  it++;
                }
              }
            } else {
              succ_valid = valid_loads;
              changed = true;
            }
          }
        }
      } while (changed && _section->ordering() < BlockOrdering::Topological);
    }

    static bool can_recompute(Inst* inst, const Closure& closure) {
      if (dynmatch(LoadInst, load, inst)) {
        const std::vector<LoadInst*>& valid_loads = closure.valid_loads;
        return load->flags().has(LoadFlags::Pure) ||
               std::find(valid_loads.begin(), valid_loads.end(), load) != valid_loads.end();
      }
      return CodeSinking::can_sink(inst);
    }

    void populate_captures(Closure& closure) {
      MinCut min_cut;
      MinCut::NodeId source = min_cut.node();
      MinCut::NodeId sink = min_cut.node();

      std::map<NamedValue*, std::pair<MinCut::NodeId, MinCut::NodeId>> nodes;
      std::vector<NamedValue*> open;
      auto split_nodes = [&](NamedValue* value) {
        auto [it, inserted] = nodes.try_emplace(value);
        if (inserted) {
          it->second = { min_cut.node(), min_cut.node() };
          min_cut.edge(it->second.first, it->second.second, 1);
          open.push_back(value);
        }
        return it->second;
      };

      for (NamedValue* value : closure.live) {
        min_cut.edge(split_nodes(value).second, sink, MinCut::INFINITE);
      }

      size_t max_expanded = closure.live.size() + _config.recompute_budget;
      for (size_t it = 0; it < open.size(); it++) {
        NamedValue* value = open[it];

        MinCut::NodeId input = nodes.at(value).first;
        if (dynmatch(Inst, inst, value); inst && it < max_expanded && can_recompute(inst, closure)) {
          for (Value* arg : inst->args()) {
            if (arg->is_named()) {
              min_cut.edge(split_nodes((NamedValue*) arg).second, input, MinCut::INFINITE);
            }
          }
        } else {
          min_cut.edge(source, input, MinCut::INFINITE);
        }
      }

      std::vector<bool> sink_side = min_cut.solve(source, sink);
      for (const auto& [value, split] : nodes) {
        if (!sink_side[split.first] && sink_side[split.second]) {
          closure.add(value);
        }
      }
    }

    void populate_captures() {
      for (auto& [inst, closure] : _closures) {
        if (!closure.reuse) {
          populate_captures(closure);
        }
      }
    }

    void set_ids() {
      uint32_t id = 1;
      for (auto& [inst, closure] : _closures) {
        if (!closure.reuse) {
          closure.id = id++;
        }
      }
    }

    void find_frontiers() {
      std::unordered_map<Block*, std::set<Block*>> dom_frontiers;
      dom_frontiers = DominatorTree(_section).frontiers();

      std::queue<Block*> open;

      for (Block* block : *_section) {
        for (Inst* inst : *block) {
          if (_closures.find(inst) != _closures.end()) {
            open.push(block);
            break;
          }
        }
      }

      while (!open.empty()) {
        Block* block = open.front();
        open.pop();

        for (Block* frontier : dom_frontiers[block]) {
          if (_frontiers.find(frontier) == _frontiers.end()) {
            _frontiers.emplace(frontier, Frontier());
            open.push(frontier);
          }
        }
      }
    }
  public:
    ReentryClosures(Section* section,
                    BindingTimeGroups& binding_time_groups,
                    const Config& config = Config()):
        _section(section),
        _binding_time_groups(&binding_time_groups),
        _config(config) {
      
      assert(section->ordering() >= BlockOrdering::Natural);

      find_reentry_points();
      find_closure_reuse();
      set_ids();
      find_frontiers();
      populate_closures_and_frontiers();
      find_valid_loads();
      populate_captures();
      collect_captured();
    }

    ReentryClosures(Section* section,
                    const std::set<Inst*>& reentry_points,
                    const Config& config = Config()):
        _section(section),
        _config(config) {

      assert(section->ordering() >= BlockOrdering::Natural);

      for (Inst* inst : reentry_points) {
        _closures.emplace(inst, Closure());
      }

      set_ids();
      find_frontiers();
      populate_closures_and_frontiers();
      find_valid_loads();
      populate_captures();
      collect_captured();
    }

    ReentryClosures(const ReentryClosures& reentry_closures, Clone& clone):
        _section(clone.cloned_section()) {

      assert(reentry_closures._section == clone.section());

      for (const auto& [inst, closure] : reentry_closures._closures) {
        Inst* cloned_inst = dynamic_cast<Inst*>(clone.at(inst));
        assert(cloned_inst);
        _closures.emplace(cloned_inst, closure.to_cloned(clone));
      }

      for (const auto& [block, frontier] : reentry_closures._frontiers) {
        _frontiers.emplace(clone.at(block), frontier.to_cloned(clone));
      }

      collect_captured();
    }

    auto begin() const { return _closures.begin(); }
    auto end() const { return _closures.end(); }

    bool has(Inst* inst) const {
      return _closures.find(inst) != _closures.end();
    }

    bool is_captured(NamedValue* value) const {
      return _captured.find(value) != _captured.end();
    }

    Closure& at(Inst* inst) {
      assert(has(inst));
      return _closures.at(inst);
    }

    Closure& reusing_at(Inst* inst) {
      if (at(inst).reuse) {
        return at(at(inst).reuse);
      } else {
        return at(inst);
      }
    }

    bool is_frontier(Block* block) const {
      return _frontiers.find(block) != _frontiers.end();
    }

    Frontier& frontier(Block* block) {
      assert(is_frontier(block));
      return _frontiers.at(block);
    }

    size_t max_size() const {
      size_t max = 0;
      for (const auto& [inst, closure] : _closures) {
        if (!closure.reuse && closure.size > max) {
          max = closure.size;
        }
      }
      return max;
    }

    ReentryClosures to_cloned(Clone& clone) const {
      return ReentryClosures(*this, clone);
    }

    void write(std::ostream& stream) const {
      InfoWriter info_writer;
      info_writer.inst = [&](std::ostream& stream, Inst* inst) {
        if (_closures.find(inst) != _closures.end()) {
          const Closure& closure = _closures.at(inst);
          if (closure.reuse) {
            stream << "Reuse closure of ";
            closure.reuse->write_arg(stream);
          } else {
            stream << "Closure of size " << closure.size << " capturing ";
            bool is_first = true;
            for (const auto& capture : closure.captures) {
              if (!is_first) {
                stream << ", ";
              }
              capture.value->write_arg(stream);
              is_first = false;
            }
          }
        }
      };
      info_writer.block = [&](std::ostream& stream, Block* block) {
        if (_frontiers.find(block) != _frontiers.end()) {
          const Frontier& frontier = _frontiers.at(block);
          stream << "Frontier capturing ";
          bool is_first = true;
          for (NamedValue* value : frontier.values) {
            if (!is_first) {
              stream << ", ";
            }
            value->write_arg(stream);
            is_first = false;
          }
        }
      };
      _section->write(stream, &info_writer);
    }
  };

  // Adds a closure argument to the given section which is used to pick up execution from
  // a given closure.
  class SliceReentryClosures: public Pass<SliceReentryClosures> {
  private:
    Section* _section;
    ReentryClosures& _closures;

    Builder _builder;
    Block* _original_entry;
    std::unordered_map<Inst*, JumpInst*> _entry_jumps;
    std::unordered_map<Block*, std::map<Value*, Value*>> _substs_at_entry;

    bool is_split_point(Inst* inst) const {
      return _closures.has(inst) && !_closures.at(inst).reuse;
    }

    void slice_blocks() {
      _substs_at_entry.emplace(
        _original_entry,
        std::map<Value*, Value*>()
      );

      Block* block = _original_entry;
      while (block) {
        Block* next_block = block->next();

        if (block->name() == SIZE_MAX) {
          block = next_block;
          continue;
        }
        
        std::map<Value*, Value*> substs;
        if (_closures.is_frontier(block)) {
          ReentryClosures::Frontier& frontier = _closures.frontier(block);
          std::vector<Arg*> args;
          for (NamedValue* value : frontier.values) {
            Arg* arg = _builder.alloc_arg(value->type(), args.size() + block->args().size());
            substs.emplace(value, arg);
            args.push_back(arg);
          }
          _builder.add_args_to_block(block, args);
        } else {
          substs = _substs_at_entry.at(block);
        }

        Inst* inst = *block->begin();
        while (inst && !is_split_point(inst)) {
          inst->substitute_args(substs);
          inst = inst->next();
        }

        _builder.move_before(block, inst);

        while (inst) {
          Inst* next_inst = inst->next();

          if (is_split_point(inst)) {
            ReentryClosures::Closure& closure = _closures.at(inst);

            std::vector<Arg*> args;
            std::vector<Value*> jump_args;
            std::map<Value*, Value*> new_substs;
            for (NamedValue* value : closure.live) {
              Arg* arg = _builder.alloc_arg(value->type(), args.size());
              new_substs.emplace(value, arg);
              args.push_back(arg);
              jump_args.push_back(value);
            }

            Block* new_block = _builder.build_block_before(next_block, args);

            _builder.build_jump(new_block, jump_args)->substitute_args(substs);
            _builder.move_to_end(new_block);

            _entry_jumps.at(inst)->set_block(new_block);

            substs = new_substs;
          }

          block->remove(inst);
          _builder.insert(inst);

          inst->substitute_args(substs);

          inst = next_inst;
        }

        _builder.add_args_to_terminator(_builder.block(), [&](Block* block) {
          std::vector<Value*> args;
          if (_closures.is_frontier(block)) {
            ReentryClosures::Frontier& frontier = _closures.frontier(block);
            for (Value* value : frontier.values) {
              if (substs.find(value) != substs.end()) {
                args.push_back(substs.at(value));
              } else {
                args.push_back(value);
              }
            }
          }
          return args;
        });

        for (Block* succ : _builder.block()->successors()) {
          if (!_closures.is_frontier(succ)) {
            if (_substs_at_entry.find(succ) == _substs_at_entry.end()) {
              _substs_at_entry.emplace(succ, substs);
            } else {
              assert(_substs_at_entry[succ] == substs && "Invariant broken. Re-convergence from different closures requires a frontier.");
            }
          }
        }

        block = next_block;
      }
    }

    void recompute(NamedValue* value, const BlockMap<Block*>& blocks, NameMap<Value*>& values) {
      if (!values[value]) {
        Inst* inst = (Inst*) value;
        for (Value* arg : inst->args()) {
          if (arg->is_named()) {
            recompute((NamedValue*) arg, blocks, values);
          }
        }
        values[value] = Clone::clone(inst, _builder, blocks, values);
      }
    }

    void build_dispatcher() {
      Block* original_entry = _section->entry();
      Block* dispatch_entry = _builder.build_block_before(original_entry, {
        /* closure */ Type::Ptr
      });
      _builder.move_to_end(dispatch_entry);
      Value* id = _builder.build_load(
        _builder.entry_arg(0),
        Type::Int32,
        LoadFlags::None,
        AliasingGroup(0),
        0
      );

      Block* invalid_id = _builder.build_block_before(original_entry, {});
      _builder.move_to_end(invalid_id);
      _builder.build_exit(); // Unreachable

      BlockMap<Block*> blocks(_section);
      NameMap<Value*> values(_section);

      Block* else_block = invalid_id;
      for (auto& [inst, closure] : _closures) {
        if (!closure.reuse) {
          Block* check_block = _builder.build_block_before(else_block, {});
          Block* load_block = _builder.build_block_before(else_block, {});
          
          _builder.move_to_end(check_block);
          _builder.build_branch(
            _builder.build_eq(id, _builder.build_const(Type::Int32, closure.id)),
            load_block,
            else_block
          );

          _builder.move_to_end(load_block);
          values.fill(nullptr);
          for (const ReentryClosures::Capture& capture : closure.captures) {
            values[capture.value] = _builder.build_load(
              _builder.entry_arg(0),
              capture.value->type(),
              LoadFlags::None,
              AliasingGroup(0),
              capture.offset
            );
          }

          std::vector<Value*> live_values;
          for (NamedValue* value : closure.live) {
            recompute(value, blocks, values);
            live_values.push_back(values[value]);
          }

          _entry_jumps.emplace(inst, _builder.build_jump(nullptr, live_values));

          
          else_block = check_block;
        }
      }

      _builder.move_to_end(dispatch_entry);
      _builder.build_jump(else_block);
    }
  public:
    SliceReentryClosures(Section* section, ReentryClosures& closures):
        Pass(section),
        _section(section),
        _closures(closures),
        _builder(section),
        _original_entry(section->entry()) {
      
      build_dispatcher();
      slice_blocks();
    }
  };

  class Mem2Reg: public Pass<Mem2Reg> {
  private:
    class BitVector {
    private:
      std::vector<uint64_t> _words;
      size_t _size = 0;
    public:
      BitVector() {}
      BitVector(size_t size): _words((size + 63) / 64, 0), _size(size) {}

      void assign(size_t size, bool value) {
        _size = size;
        _words.assign((size + 63) / 64, value ? ~uint64_t(0) : 0);
      }

      void set(size_t idx) { _words[idx / 64] |= uint64_t(1) << (idx % 64); }
      void clear(size_t idx) { _words[idx / 64] &= ~(uint64_t(1) << (idx % 64)); }
      bool test(size_t idx) const { return (_words[idx / 64] >> (idx % 64)) & 1; }

      void or_with(const BitVector& other) {
        for (size_t w = 0; w < _words.size(); w++) {
          _words[w] |= other._words[w];
        }
      }

      bool operator==(const BitVector& other) const { return _words == other._words; }
      bool operator!=(const BitVector& other) const { return _words != other._words; }
    };

    struct BlockData {
      size_t original_arg_count = 0;
      BitVector live; // Live allocas at entry, one bit per alloca index
      std::vector<Value*> values_at_entry; // Values at entry, indexed by alloca index (nullptr = unknown)
      std::vector<Value*> values_at_exit;  // Values at exit, indexed by alloca index (nullptr = unknown)
      std::map<AllocaInst*, Arg*> args;
    };

    Section* _section = nullptr;
    NameMap<size_t> _alloca_index; // alloca name -> dense index, SIZE_MAX if not lowerable
    std::vector<AllocaInst*> _lowerable_allocas; // dense index -> alloca
    std::vector<Type> _types;
    BlockMap<BlockData> _blocks;
    std::map<LoadInst*, Value*> _loads;
    Builder _builder;

    bool matches_type(AllocaInst* alloca, Type type) {
      size_t index = _alloca_index[alloca];
      if (index == SIZE_MAX) {
        return false;
      }
      if (_types[index] == Type::Void) {
        _types[index] = type;
      }
      return _types[index] == type;
    }

    void find_lowerable_allocas() {
      _alloca_index.init(_section);
      _alloca_index.fill(SIZE_MAX);

      for (Inst* inst : *_section->entry()) {
        if (dynmatch(AllocaInst, alloca, inst)) {
          _alloca_index[alloca] = _lowerable_allocas.size();
          _lowerable_allocas.push_back(alloca);
        }
      }

      _types.assign(_lowerable_allocas.size(), Type::Void);

      for (Block* block : *_section) {
        for (Inst* inst : *block) {
          if (dynmatch(StoreInst, store, inst)) {
            if (dynmatch(AllocaInst, alloca, store->value())) {
              _alloca_index[alloca] = SIZE_MAX;
            } else if (dynmatch(AllocaInst, alloca, store->ptr())) {
              if (store->is_volatile() || store->offset() != 0 || !matches_type(alloca, store->value()->type())) {
                _alloca_index[alloca] = SIZE_MAX;
              }
            }
          } else if (dynmatch(LoadInst, load, inst)) {
            if (dynmatch(AllocaInst, alloca, load->ptr())) {
              if (load->is_volatile() || load->offset() != 0 || !matches_type(alloca, load->type())) {
                _alloca_index[alloca] = SIZE_MAX;
              }
            }
          } else if (!dynamic_cast<MetadataInst*>(inst)) {
            for (Value* arg : inst->args()) {
              if (dynmatch(AllocaInst, alloca, arg)) {
                _alloca_index[alloca] = SIZE_MAX;
              }
            }
          }
        }
      }

      // remove allocas that were marked non-lowerable, keeping the vector dense
      std::vector<AllocaInst*> filtered;
      for (AllocaInst* alloca : _lowerable_allocas) {
        if (_alloca_index[alloca] != SIZE_MAX) {
          _alloca_index[alloca] = filtered.size();
          filtered.push_back(alloca);
        }
      }
      _lowerable_allocas = std::move(filtered);
    }

    void find_liveness() {
      // TODO: Optimize with queue
      size_t n = _lowerable_allocas.size();
      _blocks.init(_section);

      // Initialize live/value vectors for all blocks
      for (Block* block : *_section) {
        _blocks[block].original_arg_count = block->args().size();
        _blocks[block].live.assign(n, false);
        _blocks[block].values_at_entry.assign(n, nullptr);
        _blocks[block].values_at_exit.assign(n, nullptr);
      }

      bool changed = true;
      while (changed) {
        changed = false;

        for (Block* block : _section->rev_range()) {
          BitVector live(n);
          for (Block* succ : block->successors()) {
            live.or_with(_blocks[succ].live);
          }

          for (Inst* inst : block->rev_range()) {
            if (dynmatch(StoreInst, store, inst)) {
              if (dynmatch(AllocaInst, alloca, store->ptr())) {
                size_t idx = _alloca_index[alloca];
                if (idx != SIZE_MAX) {
                  live.clear(idx);
                }
              }
            } else if (dynmatch(LoadInst, load, inst)) {
              if (dynmatch(AllocaInst, alloca, load->ptr())) {
                size_t idx = _alloca_index[alloca];
                if (idx != SIZE_MAX) {
                  live.set(idx);
                  _loads[load] = nullptr;
                }
              }
            }
          }

          if (live != _blocks[block].live) {
            _blocks[block].live = live;
            changed = true;
          }
        }
      }
    }

    void find_values() {
      // TODO: Optimize with queue

      bool changed = true;

      while (changed) {
        changed = false;
        for (Block* block : *_section) {
          std::vector<Value*> values = _blocks[block].values_at_entry;
          for (Inst* inst : *block) {
            if (dynmatch(StoreInst, store, inst)) {
              if (dynmatch(AllocaInst, alloca, store->ptr())) {
                size_t idx = _alloca_index[alloca];
                if (idx != SIZE_MAX) {
                  Value* value = store->value();
                  if (dynmatch(LoadInst, load, value)) {
                    if (_loads.find(load) != _loads.end()) {
                      value = _loads.at(load);
                    }
                  }
                  values[idx] = value;
                }
              }
            } else if (dynmatch(LoadInst, load, inst)) {
              if (dynmatch(AllocaInst, alloca, load->ptr())) {
                size_t idx = _alloca_index[alloca];
                if (idx != SIZE_MAX) {
                  Value* value = values[idx];
                  if (_loads[load] != value) {
                    _loads[load] = value;
                    changed = true;
                  }
                }
              }
            }
          }

          _blocks[block].values_at_exit = values;

          for (Block* succ : block->successors()) {
            const BitVector& succ_live = _blocks[succ].live;
            std::vector<Value*>& succ_entry = _blocks[succ].values_at_entry;
            for (size_t idx = 0; idx < _lowerable_allocas.size(); idx++) {
              if (!succ_live.test(idx) || !values[idx]) continue;
              if (!succ_entry[idx]) {
                succ_entry[idx] = values[idx];
                changed = true;
              } else if (succ_entry[idx] != values[idx]) {
                AllocaInst* alloca = _lowerable_allocas[idx];
                if (_blocks[succ].args.find(alloca) == _blocks[succ].args.end()) {
                  Arg* arg = _builder.alloc_arg(values[idx]->type(), _blocks[succ].args.size() + succ->args().size());
                  _blocks[succ].args[alloca] = arg;
                  succ_entry[idx] = arg;
                  changed = true;
                }
              }
            }
          }
        }
      }
    }

    void apply() {
      for (Block* block : *_section) {
        for (auto it = block->begin(); it != block->end(); ) {
          Inst* inst = *it;

          for (size_t it = 0; it < inst->arg_count(); it++) {
            if (dynmatch(LoadInst, load, inst->arg(it))) {
              if (_loads.find(load) != _loads.end()) {
                inst->set_arg(it, _loads.at(load));
              }
            }
          }

          if (dynmatch(MetadataInst, metadata, inst)) {
            if (std::any_of(metadata->args().begin(), metadata->args().end(), [&](Value* arg) {
              if (dynmatch(AllocaInst, alloca, arg)) {
                return _alloca_index[alloca] != SIZE_MAX;
              }
              return false;
            })) {
              it = it.erase();
              continue;
            }
          } else if (dynmatch(LoadInst, load, inst)) {
            if (_loads.find(load) != _loads.end()) {
              it = it.erase();
              continue;
            }
          } else if (dynmatch(StoreInst, store, inst)) {
            if (dynmatch(AllocaInst, alloca, store->ptr())) {
              if (_alloca_index[alloca] != SIZE_MAX) {
                it = it.erase();
                continue;
              }
            }
          }

          it++;
        }
      }

      size_t original_block_count = _blocks.size();
      for (Block* block : *_section) {
        if (block->name() >= original_block_count) {
          continue; // This is a newly inserted jump block
        }

        BlockData& data = _blocks[block];
        lwir::Span<Arg*> args = _builder.alloc_span<Arg*>(block->args().size() + data.args.size()).zeroed();
        for (Arg* arg : block->args()) {
          args[arg->index()] = arg;
        }
        for (auto& [alloca, arg] : data.args) {
          assert(args[arg->index()] == nullptr);
          args[arg->index()] = arg;
        }
        block->set_args(args);

        _builder.add_args_to_terminator(block, [&](Block* target) {
          BlockData& target_data = _blocks[target];
          std::vector<Value*> args(target_data.args.size());
          for (auto& [alloca, arg] : target_data.args) {
            args[arg->index() - target_data.original_arg_count] = data.values_at_exit[_alloca_index[alloca]];
          }
          return args;
        });
      }

      for (AllocaInst* alloca : _lowerable_allocas) {
        // Only allocas in the entry block are lowerable
        _section->entry()->remove(alloca);
      }
    }
  public:
    Mem2Reg(Section* section): Pass(section), _section(section), _builder(section) {
      assert(section->ordering() >= BlockOrdering::Dominator);
     
      find_lowerable_allocas();
      find_liveness();
      find_values();
      apply();
    }
  };
}
