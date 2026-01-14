# RAMRAM Examples

This directory contains sample programs demonstrating the features of the RAMRAM language.

## 1. Hello World (`hello.ram`)
Demonstrates:
- Basic printing
- Variable declaration
- Arithmetic operations

## 2. Fibonacci (`fibonacci.ram`)
Demonstrates:
- Loops (`for`)
- Variable reassignment
- Logic flow

## 3. Arrays (`arrays.ram`)
Demonstrates:
- Array declaration (`[1, 2, 3]`)
- Array indexing (`arr[i]`)
- Array modification (`arr[i] = val`)
- Iterating over arrays

## Running Examples

```bash
./ramram examples/hello.ram
./ramram examples/fibonacci.ram
./ramram examples/arrays.ram
```

## Note on Functions
Currently, passing parameters to functions that are used in loop conditions or complex logic might be unstable. These examples use `main` function logic to ensure stability.
