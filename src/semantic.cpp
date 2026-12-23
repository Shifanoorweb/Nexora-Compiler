// ============================================================================
// CLEAR Semantic Analyzer
// Reads  : ast.txt            (written by syntax.cpp)
// Writes : semantic_errors.txt, semantic_symbols.txt
// Build  : g++ semantic.cpp -o semantic
// Run    : semantic            (run the lexer and syntax analyzer first)
//
// How it works (3 ideas only):
//   1. Load ast.txt back into a tree of Nodes.
//   2. Keep a stack of scopes. Each scope maps a name to a Symbol.
//   3. Walk the tree. typeOf() gives the type of an expression,
//      checkStatement() checks one statement. Every rule from the CLEAR
//      specification is one small "if" that calls error().
// ============================================================================

#include <iostream>
#include <fstream>
#include <iomanip>
#include <string>
#include <vector>
#include <map>
#include <cstdlib>

using namespace std;

// ---------------------------------------------------------------------------
// 1. AST loading
// ---------------------------------------------------------------------------
struct Node {
    string label;          // e.g. "VariableDeclaration: whole age"
    int line;              // source line
    vector<Node*> kids;
};

// "VariableDeclaration: whole age" -> "VariableDeclaration"
string kindOf(const string& label) {
    size_t c = label.find(':');
    return c == string::npos ? label : label.substr(0, c);
}

// "VariableDeclaration: whole age" -> "whole age"
string textOf(const string& label) {
    size_t c = label.find(": ");
    return c == string::npos ? "" : label.substr(c + 2);
}

// ast.txt: two spaces of indentation per level, then "label @line"
Node* loadAST(const string& filename) {
    ifstream in(filename.c_str());
    if (!in) return NULL;

    vector<Node*> path;    // path[d] = latest node seen at depth d
    Node* root = NULL;
    string text;
    while (getline(in, text)) {
        if (!text.empty() && text[text.size() - 1] == '\r') text.erase(text.size() - 1);
        size_t spaces = text.find_first_not_of(' ');
        if (spaces == string::npos) continue;

        Node* n = new Node();
        size_t at = text.rfind(" @");
        if (at == string::npos) { at = text.size(); n->line = 0; }
        else n->line = atoi(text.c_str() + at + 2);
        n->label = text.substr(spaces, at - spaces);

        size_t depth = spaces / 2;
        path.resize(depth);
        if (depth == 0) root = n;
        else path[depth - 1]->kids.push_back(n);
        path.push_back(n);
    }
    return root;
}

// ---------------------------------------------------------------------------
// 2. Symbol table and scopes
// ---------------------------------------------------------------------------
struct Symbol {
    string name;
    string kind;                 // "variable", "parameter" or "function"
    string type;                 // variable type, or the return type of a function
    vector<string> paramTypes;   // functions only
    string scopeName;
    int level;                   // 0 = global
    int line;                    // declaration line
    bool init;                   // does it currently hold a value?
};

struct Scope {
    string name;
    map<string, int> names;      // name -> index in 'table'
    vector<int> tempInit;        // variables initialised only until this scope ends
};

vector<Symbol> table;            // every symbol ever declared (printed at the end)
vector<Scope> scopes;            // scopes[0] is the global scope

int errorCount = 0;
ofstream errorFile;
int loopDepth = 0;               // how many loops we are inside
string currentFunction = "";     // "" when not inside a function
string currentReturn = "";

void error(int line, const string& message) {
    errorCount++;
    string full = "[SEMANTIC ERROR] Line " + to_string(line) + ": " + message;
    cerr << full << "\n";
    errorFile << full << "\n";
}

void pushScope(const string& name) {
    Scope s;
    s.name = name;
    scopes.push_back(s);
}

void popScope() {
    // Variables initialised inside a nested block are not trusted afterwards (spec 8.2)
    for (size_t i = 0; i < scopes.back().tempInit.size(); i++)
        table[scopes.back().tempInit[i]].init = false;
    scopes.pop_back();
}

// Adds a symbol to the CURRENT scope. Returns false if the name already exists there.
bool declare(const string& name, const string& kind, const string& type, int line,
             bool init, const vector<string>& paramTypes) {
    Scope& here = scopes.back();
    if (here.names.count(name)) {
        error(line, "'" + name + "' is already declared in this scope (line " +
                    to_string(table[here.names[name]].line) + ").");
        return false;
    }
    Symbol s;
    s.name = name;
    s.kind = kind;
    s.type = type;
    s.paramTypes = paramTypes;
    s.scopeName = here.name;
    s.level = (int)scopes.size() - 1;
    s.line = line;
    s.init = init;
    table.push_back(s);
    here.names[name] = (int)table.size() - 1;
    return true;
}

// Searches inner scope -> outer scope. Functions are ignored (calls use lookupFunction).
int lookupVariable(const string& name) {
    for (int i = (int)scopes.size() - 1; i >= 0; i--) {
        map<string, int>::iterator it = scopes[i].names.find(name);
        if (it != scopes[i].names.end() && table[it->second].kind != "function")
            return it->second;
    }
    return -1;
}

// Functions live only in the global scope.
int lookupFunction(const string& name) {
    map<string, int>::iterator it = scopes[0].names.find(name);
    if (it != scopes[0].names.end() && table[it->second].kind == "function")
        return it->second;
    return -1;
}

// Like lookupVariable but reports the error itself.
int findVariable(const string& name, int line) {
    int i = lookupVariable(name);
    if (i >= 0) return i;
    if (lookupFunction(name) >= 0) error(line, "'" + name + "' is a function, not a variable.");
    else error(line, "Undeclared identifier '" + name + "'.");
    return -1;
}

void markInitialised(int i) {
    if (table[i].init) return;
    table[i].init = true;
    // Declared in an outer scope? Then only trust it until the current block ends.
    if (table[i].level != (int)scopes.size() - 1)
        scopes.back().tempInit.push_back(i);
}

// ---------------------------------------------------------------------------
// 3. Type helpers
// ---------------------------------------------------------------------------
// "error" means "an error was already reported", so we do not report it again.
bool isNumber(const string& t) { return t == "whole" || t == "dec"; }

// Can a value of type 'value' be stored in something of type 'target'?
bool canStore(const string& target, const string& value) {
    if (target == "error" || value == "error") return true;
    if (target == value) return true;
    return target == "dec" && value == "whole";    // the only implicit conversion
}

// ---------------------------------------------------------------------------
// 4. Expressions
// ---------------------------------------------------------------------------
string typeOf(Node* n);

string literalType(const string& value) {
    if (value == "pass" || value == "fail") return "logic";
    if (value[0] == '"') return "message";
    if (value[0] == '\'') return "glyph";
    if (value.find('.') != string::npos) return "dec";
    return "whole";
}

bool isZeroLiteral(Node* n) {
    if (kindOf(n->label) != "Literal") return false;
    string value = textOf(n->label);
    return isNumber(literalType(value)) && atof(value.c_str()) == 0;
}

// Checks name, argument count and argument types. Returns the function's return type.
string checkCall(Node* call) {
    string name = textOf(call->label);

    vector<string> argTypes;                        // check the arguments first so
    for (size_t i = 0; i < call->kids.size(); i++)  // errors inside them are reported
        argTypes.push_back(typeOf(call->kids[i]));

    int f = lookupFunction(name);
    if (f < 0) {
        if (lookupVariable(name) >= 0) error(call->line, "'" + name + "' is a variable, not a function.");
        else error(call->line, "Call to undeclared function '" + name + "'.");
        return "error";
    }

    Symbol fn = table[f];
    if (argTypes.size() != fn.paramTypes.size()) {
        error(call->line, "Function '" + name + "' expects " + to_string(fn.paramTypes.size()) +
                          " argument(s) but got " + to_string(argTypes.size()) + ".");
        return fn.type;
    }
    for (size_t i = 0; i < argTypes.size(); i++)
        if (!canStore(fn.paramTypes[i], argTypes[i]))
            error(call->line, "Argument " + to_string(i + 1) + " of '" + name + "' must be " +
                              fn.paramTypes[i] + " but got " + argTypes[i] + ".");
    return fn.type;
}

string typeOfBinary(Node* n) {
    string op = textOf(n->label);
    string a = typeOf(n->kids[0]);
    string b = typeOf(n->kids[1]);
    if (a == "error" || b == "error") return "error";
    int line = n->line;

    // + - * / %
    if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%") {
        if (op == "%") {
            if (a != "whole" || b != "whole") {
                error(line, "Operator '%' needs two whole operands, found " + a + " and " + b + ".");
                return "error";
            }
        } else if (!isNumber(a) || !isNumber(b)) {
            error(line, "Operator '" + op + "' needs numeric operands, found " + a + " and " + b + ".");
            return "error";
        }
        if ((op == "/" || op == "%") && isZeroLiteral(n->kids[1]))
            error(line, "Division by the literal 0.");
        return (a == "dec" || b == "dec") ? "dec" : "whole";
    }

    // < <= > >=
    if (op == "<" || op == "<=" || op == ">" || op == ">=") {
        if (isNumber(a) && isNumber(b)) return "logic";
        error(line, "Operator '" + op + "' needs numeric operands, found " + a + " and " + b + ".");
        return "error";
    }

    // eq differ
    if (op == "eq" || op == "differ") {
        if ((isNumber(a) && isNumber(b)) || a == b) return "logic";
        error(line, "Cannot compare " + a + " with " + b + " using '" + op + "'.");
        return "error";
    }

    // plus & any |   (logical)
    if (a == "logic" && b == "logic") return "logic";
    error(line, "Operator '" + op + "' needs logic operands, found " + a + " and " + b + ".");
    return "error";
}

string typeOf(Node* n) {
    string kind = kindOf(n->label);
    string text = textOf(n->label);

    if (kind == "Literal") return literalType(text);

    if (kind == "Identifier") {
        int i = findVariable(text, n->line);
        if (i < 0) return "error";
        if (!table[i].init)
            error(n->line, "Variable '" + text + "' is used before it is initialised.");
        return table[i].type;
    }

    if (kind == "FunctionCall") {
        string t = checkCall(n);
        if (t == "empty") {
            error(n->line, "Function '" + text + "' returns empty, so it cannot be used as a value.");
            return "error";
        }
        return t;
    }

    if (kind == "UnaryOperator" && n->kids.size() == 1) {
        string t = typeOf(n->kids[0]);
        if (t == "error") return t;
        if (text == "-") {
            if (isNumber(t)) return t;
            error(n->line, "Unary '-' needs a whole or dec operand, found " + t + ".");
        } else {
            if (t == "logic") return "logic";
            error(n->line, "'" + text + "' needs a logic operand, found " + t + ".");
        }
        return "error";
    }

    if (kind == "BinaryOperator" && n->kids.size() == 2) return typeOfBinary(n);

    return "error";    // MissingExpression etc. (syntax analysis already complained)
}

// ---------------------------------------------------------------------------
// 5. Statements
// ---------------------------------------------------------------------------
void checkStatement(Node* n);

void checkStatements(Node* block) {
    for (size_t i = 0; i < block->kids.size(); i++) checkStatement(block->kids[i]);
}

void checkBlock(Node* block) {
    pushScope("block (line " + to_string(block->line) + ")");
    checkStatements(block);
    popScope();
}

void checkCondition(Node* cond, const string& keyword) {
    string t = typeOf(cond);
    if (t != "logic" && t != "error")
        error(cond->line, "Condition of '" + keyword + "' must be logic, found " + t + ".");
}

// "whole age" -> type = "whole", name = "age"
void splitTypeName(const string& text, string& type, string& name) {
    size_t space = text.find(' ');
    type = text.substr(0, space);
    name = text.substr(space + 1);
}

void checkVariableDeclaration(Node* n) {
    string type, name;
    splitTypeName(textOf(n->label), type, name);

    bool hasValue = !n->kids.empty() && !n->kids[0]->kids.empty();
    if (hasValue) {
        // checked BEFORE declaring: the variable is not visible in its own initial value
        string t = typeOf(n->kids[0]->kids[0]);
        if (!canStore(type, t))
            error(n->line, "Cannot assign " + t + " to " + type + " variable '" + name + "'.");
    }
    declare(name, "variable", type, n->line, hasValue, vector<string>());
}

bool alwaysReturns(Node* block) {
    if (block->kids.empty()) return false;
    Node* last = block->kids[block->kids.size() - 1];
    string kind = kindOf(last->label);

    if (kind == "ReturnStatement") return true;

    if (kind == "Conditional") {              // needs an 'or' branch, and every branch must return
        bool hasElse = false;
        for (size_t i = 0; i < last->kids.size(); i++) {
            Node* branch = last->kids[i];
            bool isElse = kindOf(branch->label) == "ElseBranch";
            if (isElse) hasElse = true;
            Node* body = branch->kids[isElse ? 0 : 1];
            if (!alwaysReturns(body)) return false;
        }
        return hasElse;
    }
    return false;                             // a loop never counts as a return
}

void checkStatement(Node* n) {
    string kind = kindOf(n->label);
    string text = textOf(n->label);
    int line = n->line;

    if (kind == "VariableDeclaration") {
        checkVariableDeclaration(n);

    } else if (kind == "Assignment") {
        string t = typeOf(n->kids[0]);               // right side first
        int i = findVariable(text, line);
        if (i >= 0) {
            if (!canStore(table[i].type, t))
                error(line, "Cannot assign " + t + " to " + table[i].type + " variable '" + text + "'.");
            markInitialised(i);
        }

    } else if (kind == "CallStatement") {
        checkCall(n->kids[0]);                       // an empty function is fine here

    } else if (kind == "OutputStatement") {
        typeOf(n->kids[0]);                          // tell accepts every value type

    } else if (kind == "InputStatement") {
        int i = findVariable(text, line);
        if (i >= 0) markInitialised(i);

    } else if (kind == "Conditional") {
        for (size_t i = 0; i < n->kids.size(); i++) {
            Node* branch = n->kids[i];
            string b = kindOf(branch->label);
            if (b == "ElseBranch") {
                checkBlock(branch->kids[0]);
            } else {
                checkCondition(branch->kids[0], b == "IfBranch" ? "test" : "alt");
                checkBlock(branch->kids[1]);
            }
        }

    } else if (kind == "DuringLoop") {
        checkCondition(n->kids[0], "during");
        loopDepth++;
        checkBlock(n->kids[1]);
        loopDepth--;

    } else if (kind == "ReturnStatement") {
        bool hasValue = !n->kids.empty();
        string t = hasValue ? typeOf(n->kids[0]) : "empty";
        if (currentFunction == "")
            error(line, "'yield' can only be used inside a function.");
        else if (currentReturn == "empty") {
            if (hasValue) error(line, "Function '" + currentFunction + "' returns empty, so 'yield' cannot give a value.");
        } else if (!hasValue)
            error(line, "Function '" + currentFunction + "' must yield a value of type " + currentReturn + ".");
        else if (!canStore(currentReturn, t))
            error(line, "Cannot return " + t + " from function '" + currentFunction +
                        "' declared to return " + currentReturn + ".");

    } else if (kind == "EscapeStatement") {
        if (loopDepth == 0) error(line, "'escape' can only be used inside a 'during' loop.");

    } else if (kind == "CycleStatement") {
        if (loopDepth == 0) error(line, "'cycle' can only be used inside a 'during' loop.");

    } else if (kind == "Block") {
        checkBlock(n);
    }
}

// ---------------------------------------------------------------------------
// 6. Functions and the whole program
// ---------------------------------------------------------------------------
void checkFunction(Node* f) {
    string returnType, name;
    splitTypeName(textOf(f->label), returnType, name);
    Node* params = f->kids[0];
    Node* body = f->kids[1];

    vector<string> paramTypes;
    for (size_t i = 0; i < params->kids.size(); i++) {
        string t, pname;
        splitTypeName(textOf(params->kids[i]->label), t, pname);
        paramTypes.push_back(t);
    }
    if (paramTypes.size() > 10)
        error(f->line, "Function '" + name + "' has " + to_string(paramTypes.size()) +
                       " parameters; the maximum is 10.");

    // Register the name BEFORE the body so the function can call itself (recursion).
    declare(name, "function", returnType, f->line, true, paramTypes);

    pushScope("function " + name);
    currentFunction = name;
    currentReturn = returnType;
    loopDepth = 0;

    for (size_t i = 0; i < params->kids.size(); i++) {
        string t, pname;
        splitTypeName(textOf(params->kids[i]->label), t, pname);
        declare(pname, "parameter", t, params->kids[i]->line, true, vector<string>());
    }

    checkStatements(body);      // body shares the function scope (spec 9.2)

    if (returnType != "empty" && !alwaysReturns(body))
        error(f->line, "Function '" + name + "' must yield a value on every path.");

    popScope();
    currentFunction = "";
    currentReturn = "";
}

void checkProgram(Node* root) {
    Node* globals = root->kids[0];
    Node* functions = root->kids[1];
    Node* mainBody = root->kids[2];

    pushScope("global");

    for (size_t i = 0; i < globals->kids.size(); i++) checkVariableDeclaration(globals->kids[i]);
    for (size_t i = 0; i < functions->kids.size(); i++) checkFunction(functions->kids[i]);

    pushScope("main");                      // main body is a block scope inside global
    checkStatements(mainBody);
    popScope();

    popScope();
}

// ---------------------------------------------------------------------------
// 7. Output
// ---------------------------------------------------------------------------
void printSymbols(ostream& out) {
    out << left << setw(14) << "Name" << setw(11) << "Kind" << setw(13) << "Type/Return"
        << setw(24) << "Scope" << setw(7) << "Level" << setw(22) << "Parameters"
        << setw(7) << "Init" << "Line\n";
    out << string(103, '-') << "\n";
    for (size_t i = 0; i < table.size(); i++) {
        const Symbol& s = table[i];
        string params = "-";
        if (s.kind == "function") {
            params = "(";
            for (size_t p = 0; p < s.paramTypes.size(); p++) params += (p ? ", " : "") + s.paramTypes[p];
            params += ")";
        }
        out << left << setw(14) << s.name << setw(11) << s.kind << setw(13) << s.type
            << setw(24) << s.scopeName << setw(7) << s.level << setw(22) << params
            << setw(7) << (s.kind == "function" ? "-" : (s.init ? "Yes" : "No")) << s.line << "\n";
    }
}

int main() {
    // Do not run on a program that already has syntax errors.
    ifstream syntaxErrors("syntax_errors.txt");
    string firstLine;
    if (syntaxErrors && getline(syntaxErrors, firstLine)) {
        cout << "syntax_errors.txt is not empty. Fix the syntax errors first.\n";
        return 1;
    }

    Node* root = loadAST("ast.txt");
    if (!root || root->kids.size() < 3) {
        cerr << "Cannot read ast.txt. Run the lexer and syntax analyzer first.\n";
        return 1;
    }

    errorFile.open("semantic_errors.txt");
    checkProgram(root);
    errorFile.close();

    ofstream symbolFile("semantic_symbols.txt");
    printSymbols(symbolFile);
    symbolFile.close();

    if (errorCount == 0) {
        cout << "SEMANTIC ANALYSIS SUCCESSFUL. No semantic errors.\n\n";
        printSymbols(cout);
        return 0;
    }
    cout << "\nSEMANTIC ANALYSIS FAILED. Found " << errorCount << " semantic error(s).\n";
    cout << "Errors written to semantic_errors.txt\n";
    return 1;
}
