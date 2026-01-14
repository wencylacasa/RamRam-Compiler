# RAMRAM Compiler

**RAMRAM** is an ultra-fast JIT (Just-In-Time) compiled language designed for performance and simplicity. It compiles your code directly into memory and executes it instantly.

## Features

*   **Instant Execution**: Uses a custom JIT engine to run code immediately.
*   **No Runtime Dependencies**: Does NOT require GCC or any external assembler to run your code.
*   **Blazingly Fast**: Targets 100,000+ lines/sec compilation speed.
*   **Simple Syntax**: Clean, modern syntax with type inference.

## How to Run

1.  **Write your code** in a file (e.g., `test.ram`):
    ```rust
    fn main() {
        print("Hello from RAMRAM!");
    }
    ```

2.  **Run the compiler**:
    ```bash
    ./ramram test.ram
    ```

    It will compile and execute your program instantly!

## Build & Install (For Developers)

To build the RAMRAM compiler itself (bootstrapping), you need a C compiler.

### Linux / macOS
```bash
make
```

### Windows
```cmd
gcc -O2 -std=c11 -o ramram.exe src/main.c src/lexer.c src/parser.c src/ast.c src/jit.c
```
*(Note: Windows support requires a POSIX-compatible environment like MinGW or WSL for `mmap` support currently)*

## Language Examples

### Hello World
```rust
fn main() {
    print("Hello, World!");
}
```

### Scripting
You can run code at the top level without a main function:

```rust
print("Calculating...");
let x: i32 = 10;
if x > 5 {
    print("X is big");
}
```

### Functions
```rust
fn add(a: i32, b: i32) i32 {
    return a + b;
}
```

### Structs and Methods
RAMRAM supports object-oriented programming with structs and methods:

```rust
struct Vector3 {
    x,
    y,
    z
}

impl Vector3 {
    fn magnitude() {
        let xx = self.x * self.x;
        let yy = self.y * self.y;
        let zz = self.z * self.z;
        return xx + yy + zz;
    }
}

fn main() {
    let v = new Vector3;
    v.x = 10;
    v.y = 20;
    v.z = 30;
    
    print("Magnitude Squared:");
    print_num(v.magnitude());
}
```

### Function Chaining
You can call functions from other functions (forward references are supported!):

```rust
fn main() {
    print("Calling helper...");
    helper();
}

fn helper() {
    print("Inside helper!");
}
```

### Arrays
RAMRAM supports dynamic arrays with literals, indexing, and assignment:

```rust
fn main() {
    // Array literal
    let arr = [10, 20, 30, 40, 50];
    
    // Array indexing
    print("arr[0] = ", arr[0]);
    print("arr[2] = ", arr[2]);
    
    // Array assignment
    arr[1] = 99;
    print("After assignment: arr[1] = ", arr[1]);
    
    // Arrays with variables
    let x = 100;
    let y = 200;
    let arr2 = [x, y, 300];
    print("arr2: ", arr2[0], ", ", arr2[1], ", ", arr2[2]);
}
```

## How it's Made (Architecture)

RAMRAM is built from scratch in **C** to ensure maximum performance and minimal overhead. The compiler pipeline consists of:

1.  **Lexer** (`src/lexer.c`): Scans the source code and produces a stream of tokens.
2.  **Parser** (`src/parser.c`): Consumes tokens to build an Abstract Syntax Tree (AST).
3.  **JIT Compiler** (`src/jit.c`): Traverses the AST and directly emits **x86-64 machine code** into memory.
4.  **Execution**: The memory page containing the generated code is marked as executable (using `mmap` and `mprotect`), and the CPU jumps directly to it.

This "Single-Pass JIT" approach eliminates the need for intermediate object files, linking, or external assemblers, resulting in near-instant compilation times.

## Technology Stack

*   **Language**: C11 (Standard C)
*   **Target Architecture**: x86-64 (AMD64)
*   **Memory Management**: Custom stack-based allocation for locals, `malloc` for structs
*   **System Calls**: Uses Linux/POSIX system calls (`mmap`, `mprotect`) for memory execution permissions
*   **Build System**: GNU Make

## Configuration

RAMRAM is designed to be simple and "zero-config" for users. However, developers can tune the compiler by modifying constants in `src/jit.c`:

*   `INITIAL_CAPACITY`: Initial size of the JIT code buffer (default: 4096 bytes)
*   `MAX_LOCALS`: Maximum number of local variables per function (default: 256)
*   `MAX_STRUCTS`: Maximum number of defined structs (default: 32)
*   `MAX_FUNCS`: Maximum number of defined functions (default: 64)

To apply changes, simply edit the file and run `make` again.

## Roadmap

**Completed:**
- [x] Basic JIT compilation with x86-64 code generation
- [x] Structs and methods with `self` support
- [x] Function parameters
- [x] Array bounds checking (runtime)ferences
- [x] Multi-argument print (PHP-style: `print("Value: ", x)`)
- [x] Arrays and dynamic indexing
- [x] Essential operators (%, ==, !=, &&, ||)
- [x] For loops and iterators

**Completed - Language is Ready!**
RAMRAM now has all essential features for practical programming:
- ✅ Blazingly fast JIT compilation
- ✅ Structs and methods (OOP)
- ✅ Arrays and indexing
- ✅ All essential operators
- ✅ For loops
- ✅ Multi-argument print

**Future Enhancements:**
- [ ] Generics/templates for structs
- [ ] Traits/interfaces
- [ ] Standard library (file I/O, networking, etc.)
- [ ] ARM64 support
- [ ] Optimization passes (constant folding, dead code elimination)
- [ ] Debugging support (source maps, breakpoints)
