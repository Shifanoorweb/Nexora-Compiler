# Nexora – Custom Programming Language Compiler

A university Compiler Design project implementing a compiler pipeline for a
custom programming language.

## Compiler pipeline

1. **Lexical analysis** (`src/clear_lexer.cpp`)
   - Uses a hand-written transition-table DFA and maximal-munch tokenization.
   - Recognizes language tokens and reports lexical errors.
   - Writes `output.txt` and `symboltable.txt`.

2. **Syntax analysis** (`src/syntax.cpp`)
   - Uses recursive-descent parsing.
   - Checks the grammatical structure of the token stream.
   - Generates `ast.txt` and `syntax_errors.txt`.

3. **Semantic analysis** (`src/semantic.cpp`)
   - Checks declarations, scopes and types.
   - Reads the AST produced by syntax analysis.
   - Writes semantic error and symbol reports.

## Project structure

```text
Nexora-Compiler/
├── src/
│   ├── clear_lexer.cpp
│   ├── syntax.cpp
│   └── semantic.cpp
├── tests/
│   ├── test_valid.clr
│   ├── test_errors.clr
│   └── invalid1.clr ... invalid10.clr
├── .gitignore
└── README.md
```

## Requirements

- A C++ compiler such as GCC (g++).
- A terminal opened in the repository's root directory.

## Build

Compile each stage from the repository root:

```bash
g++ src/clear_lexer.cpp -o lexer
g++ src/syntax.cpp -o syntax
g++ src/semantic.cpp -o semantic
```

On Windows, these commands produce `lexer.exe`, `syntax.exe` and
`semantic.exe`. On Linux/macOS, they produce `lexer`, `syntax` and `semantic`.

## Run the valid test

Run the stages in order, from the repository root.

**Windows PowerShell:**
```powershell
.\lexer.exe tests/test_valid.clr
.\syntax.exe
.\semantic.exe
```

**Linux/macOS:**
```bash
./lexer tests/test_valid.clr
./syntax
./semantic
```

The lexer writes `output.txt`; the parser reads it and writes `ast.txt`;
the semantic analyzer then reads `ast.txt`. Generated reports are ignored by
Git and can be recreated by running the compiler.

## Test programs

- `test_valid.clr` – valid sample program.
- `test_errors.clr` and `invalid*.clr` – test inputs intended to exercise
  invalid or error-handling cases.

## Academic project

Developed collaboratively as part of a university Compiler Design project.
Add the names of all team members and your own contribution details here
before publishing, if appropriate.

## Note on naming

The repository is titled **Nexora**, while some source-code comments currently
refer to the language as **CLEAR**. Confirm the final language name and make
the naming consistent before presenting this repository publicly.
