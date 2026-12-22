# JITIR Instruction Reference

## Types

- `Type::Void`
- `Type::Int8`
- `Type::Int16`
- `Type::Int32`
- `Type::Int64`
- `Type::Float32`
- `Type::Float64`
- `Type::Ptr`

## Instructions

### Freeze

If a is poison, produce an arbitrary but fixed value. Otherwise, return a unchanged.

Arguments

- **a**: `Value*`

Return Type: `a->type()`


### Promote

Bind a value at tracing time. Insert a guard to check that the value is the same at runtime.

Arguments

- **a**: `Value*`

Return Type: `a->type()`


### AssumeConst

Bind a value at tracing time without inserting a guard.

Arguments

- **a**: `Value*`

Return Type: `a->type()`


### Select

Arguments

- **cond**: `Value*`
- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `cond->type() == Type::Bool`
- `a->type() == b->type()`

### ResizeU

Zero-extend or truncate value.

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `is_int_or_bool(a->type())`
- `is_int_or_bool(type)`

### ResizeS

Sign-extend or truncate value.

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `is_int_or_bool(a->type())`
- `is_int_or_bool(type)`

### ResizeX

Extend or truncate value. If extending, the new bits are undefined.

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `is_int_or_bool(a->type())`
- `is_int_or_bool(type)`

### IntToFloatS

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `is_int(a->type())`
- `is_float(type)`

### FloatToIntS

Convert a floating-point value to a signed integer, rounding towards zero. The result is poison if the input is NaN or the rounded value does not fit in the result type.

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `is_float(a->type())`
- `is_int(type)`

### ResizeF

Convert a floating-point value to a different floating-point width.

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `is_float(a->type())`
- `is_float(type)`

### Clz

Count leading zero bits. Zero returns the operand bit width; poison propagates.

Arguments

- **a**: `Value*`

Return Type: `a->type()`

Type Checks:

- `is_int(a->type())`

### Popcount

Arguments

- **a**: `Value*`

Return Type: `a->type()`

Type Checks:

- `is_int(a->type())`

### BitReverse

Arguments

- **a**: `Value*`

Return Type: `a->type()`

Type Checks:

- `is_int(a->type())`

### BitCast

Reinterpret the bits of a value as a different type of the same width.

Arguments

- **a**: `Value*`
- **type**: `Type`

Return Type: `type`

Type Checks:

- `type_width(a->type()) == type_width(type)`

### Load

Arguments

- **ptr**: `Value*`
- **type**: `Type`
- **flags**: `LoadFlags`
- **aliasing**: `AliasingGroup`
- **offset**: `uint64_t`

Return Type: `type`

Type Checks:

- `ptr->type() == Type::Ptr`

### Store

Arguments

- **ptr**: `Value*`
- **value**: `Value*`
- **flags**: `StoreFlags`
- **aliasing**: `AliasingGroup`
- **offset**: `uint64_t`

Return Type: `Type::Void`

Type Checks:

- `ptr->type() == Type::Ptr`

### CondLoad

Load if enable is true. Otherwise, memory is not accessed and the result is poison. A poison enable is undefined behaviour.

Arguments

- **ptr**: `Value*`
- **enable**: `Value*`
- **type**: `Type`
- **flags**: `LoadFlags`
- **aliasing**: `AliasingGroup`
- **offset**: `uint64_t`

Return Type: `type`

Type Checks:

- `ptr->type() == Type::Ptr`
- `enable->type() == Type::Bool`

### CondStore

Store if enable is true. Otherwise, memory is not accessed. A poison enable is undefined behaviour.

Arguments

- **ptr**: `Value*`
- **value**: `Value*`
- **enable**: `Value*`
- **flags**: `StoreFlags`
- **aliasing**: `AliasingGroup`
- **offset**: `uint64_t`

Return Type: `Type::Void`

Type Checks:

- `ptr->type() == Type::Ptr`
- `enable->type() == Type::Bool`

### Alloca

Allocate a fixed number of bytes on the stack.

Arguments

- **size**: `uint64_t`
- **align**: `uint32_t`

Return Type: `Type::Ptr`

Type Checks:

- `size > 0`
- `align >= 1`

### AddPtr

Arguments

- **ptr**: `Value*`
- **offset**: `Value*`

Return Type: `Type::Ptr`

Type Checks:

- `ptr->type() == Type::Ptr`
- `offset->type() == Type::Int64`

### Add

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### Sub

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### Mul

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### MulHighU

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### DivS

Signed division. A zero or poison divisor is undefined behaviour, as is dividing the minimum value or poison by -1.

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### DivU

Unsigned division. A zero or poison divisor is undefined behaviour.

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### ModS

Signed remainder. A zero or poison divisor is undefined behaviour, as is dividing the minimum value or poison by -1.

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### ModU

Unsigned remainder. A zero or poison divisor is undefined behaviour.

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### And

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int_or_bool(a->type())`

### Or

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int_or_bool(a->type())`

### Xor

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int_or_bool(a->type())`

### ShrU

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### ShrS

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### Shl

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### RotL

Rotate left by the unsigned count. A count at least as large as the operand bit width or a poison operand produces poison.

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### RotR

Rotate right by the unsigned count. A count at least as large as the operand bit width or a poison operand produces poison.

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### AddF

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_float(a->type())`

### SubF

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_float(a->type())`

### MulF

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_float(a->type())`

### DivF

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `a->type()`

Type Checks:

- `a->type() == b->type()`
- `is_float(a->type())`

### Eq

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `Type::Bool`

Type Checks:

- `a->type() == b->type()`

### LtU

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `Type::Bool`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### LtS

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `Type::Bool`

Type Checks:

- `a->type() == b->type()`
- `is_int(a->type())`

### LtFO

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `Type::Bool`

Type Checks:

- `a->type() == b->type()`
- `is_float(a->type())`

### LtFU

Arguments

- **a**: `Value*`
- **b**: `Value*`

Return Type: `Type::Bool`

Type Checks:

- `a->type() == b->type()`
- `is_float(a->type())`

### Call

Call a function pointer. The call may read and write memory in its aliasing group. Group 0 may alias any group.

Arguments

- **callee**: `Value*`
- **args**: Variable number of arguments
- **type**: `Type`
- **call_conv**: `CallConv`
- **flags**: `CallFlags`
- **aliasing**: `AliasingGroup`

Return Type: `type`

Type Checks:

- `callee->type() == Type::Ptr`

### Branch

Conditional jump.

Arguments

- **cond**: `Value*`
- **true_block**: `Block*`
- **false_block**: `Block*`

Return Type: `Type::Void`

Type Checks:

- `cond->type() == Type::Bool`

### Jump

Unconditional jump.

Arguments

- **args**: Variable number of arguments
- **block**: `Block*`

Return Type: `Type::Void`


### Exit

Return from section.

Arguments


Return Type: `Type::Void`


### Metadata

Optional annotation with a variable operand list

Arguments

- **args**: Variable number of arguments
- **kind**: `MetadataKind`

Return Type: `Type::Void`


### ReentryPoint

Marks a point where execution may re-enter compiled code from outside. The operands are the values that are live at this point. Backends must place every operand in its canonical stack slot and assume no values are held in registers across this instruction.

Arguments

- **args**: Variable number of arguments
- **id**: `uint32_t`

Return Type: `Type::Void`


### Comment

No-op. Used for adding comments to the IR.

Arguments

- **text**: `const char*`

Return Type: `Type::Void`



