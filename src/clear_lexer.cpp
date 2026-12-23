// =====================================================================
// CLEAR lexical analyzer
// Hand-written transition-table DFA with longest match (maximal munch).
// Usage:  clear_lexer <source.clr>
// Output: output.txt (token list), symboltable.txt (unique lexemes)
// Lexical errors go to the console in the format of section 14.4:
//   [LEXICAL ERROR] Line <line_number>: <description>
// =====================================================================

#include <iostream>
#include <fstream>
#include <string>

using namespace std;

enum State
{
    ST_START = 0,

    // Identifiers
    ST_ID,     // [A-Za-z][A-Za-z0-9]*  (reserved words are picked out afterwards)
    ST_BAD_ID, // error: '_' anywhere, or digits followed by letters (e.g. 2score)

    // Numbers
    ST_NUM,             // [0-9]+
    ST_DOT,             // error: "5."  (decimal point with no digit after it)
    ST_DECIMAL,         // [0-9]+\.[0-9]+
    ST_LEAD_DOT,        // '.' at the start of a token (invalid character unless a digit follows)
    ST_LEAD_DOT_DIGITS, // error: ".5"  (decimal point with no digit before it)

    // String and character literals
    ST_STR_OPEN,  // error until the closing quote arrives: unterminated string
    ST_STRING,    // "..."
    ST_CHAR_OPEN, // error until the closing quote arrives: unterminated character literal
    ST_CHAR,      // '...'  (the content is checked after the match)

    // Relational and assignment
    ST_LT,
    ST_LE,
    ST_GT,
    ST_GE,
    ST_ASSIGN,

    // Logical symbols
    ST_AMPERSAND,
    ST_PIPE,
    ST_TILDE,

    // Arithmetic
    ST_ADD,
    ST_SUB,
    ST_MUL,
    ST_DIV,
    ST_MOD,

    // Delimiters
    ST_LPAREN,
    ST_RPAREN,
    ST_LBRACKET,
    ST_RBRACKET,
    ST_COMMA,

    // Comments and newline
    ST_LINE_COMMENT,       // <# ... up to (not including) the newline
    ST_BLOCK_COMMENT_BODY, // error until the closing '#' arrives: unterminated multi-line comment
    ST_BLOCK_COMMENT_END,  // # ... #
    ST_NEWLINE,            // statement terminator

    NUM_STATES
};

const int DEAD = -1;
const int NUM_CHARS = 256;

const int MAX_IDENTIFIER_LENGTH = 32;           // section 5.2
const long long MAX_INTEGER_VALUE = 2147483647; // section 5.4: chosen range is 32-bit signed

static int transitionTable[NUM_STATES][NUM_CHARS];

// tokenName[state] is the token type produced when the DFA stops in that state.
// An empty string means the state is not accepting.
// Two special values never become tokens:
//   "COMMENT" = lexeme is skipped,  "ERROR" = lexeme is reported as a lexical error.
static string tokenName[NUM_STATES];

struct Token
{
    string type;
    string lexeme;
    int line;
};

static string buffer;
static size_t lexemeBegin = 0;
static int currentLine = 1;
static int lexicalErrorCount = 0;

// Starts as NEWLINE so that blank lines before 'start' produce no token.
static string previousTokenType = "NEWLINE";

// Reserved words. Both spellings of a logical operator share one token type
// (plus and & are AND, any and | are OR, never and ~ are NOT).
// 'or' is the else keyword, so its token is ELSE to keep it apart from logical OR.
// eq and differ are listed in sections 5.1 and 5.9 as word operators, so they are reserved too.
static const string KEYWORDS[] = {"start", "finish", "define", "craft", "yield",
                                  "whole", "dec", "message", "logic", "glyph", "empty",
                                  "tell", "listen",
                                  "test", "alt", "or", "during", "cycle", "escape",
                                  "pass", "fail",
                                  "plus", "any", "never", "eq", "differ"};
static const string KEYWORD_TOKEN[] = {"START", "FINISH", "DEFINE", "CRAFT", "YIELD",
                                       "WHOLE", "DEC", "MESSAGE", "LOGIC", "GLYPH", "EMPTY",
                                       "TELL", "LISTEN",
                                       "TEST", "ALT", "ELSE", "DURING", "CYCLE", "ESCAPE",
                                       "PASS", "FAIL",
                                       "AND", "OR", "NOT", "EQ", "NEQ"};
static const int NUM_KEYWORDS = sizeof(KEYWORDS) / sizeof(KEYWORDS[0]);

// ---------------------------------------------------------------------
// ALGORITHM: keyword lookup by linear search over the reserved word table.
// The DFA matches every word as ST_ID first, then this decides if it is reserved.
// ---------------------------------------------------------------------
string lookupKeyword(const string &lexeme)
{
    for (int keywordIndex = 0; keywordIndex < NUM_KEYWORDS; keywordIndex++)
        if (KEYWORDS[keywordIndex] == lexeme)
            return KEYWORD_TOKEN[keywordIndex];
    return "IDENTIFIER";
}

bool isLetterOrDigit(char character)
{
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

string describeCharacter(char character)
{
    unsigned char characterCode = (unsigned char)character;
    if (characterCode >= 32 && characterCode <= 126)
        return string("'") + character + "'";
    return "(character code " + to_string(characterCode) + ")";
}

int countNewlines(const string &text)
{
    int newlineCount = 0;
    for (size_t position = 0; position < text.size(); position++)
        if (text[position] == '\n')
            newlineCount++;
    return newlineCount;
}

void reportLexicalError(int line, const string &description)
{
    cerr << "[LEXICAL ERROR] Line " << line << ": " << description << endl;
    lexicalErrorCount++;
}

// Message for each error-accepting DFA state.
string lexicalErrorMessage(int errorState, const string &lexeme)
{
    switch (errorState)
    {
    case ST_BAD_ID:
        return "Invalid identifier '" + lexeme + "'. Identifiers must begin with a letter and contain only letters and digits.";
    case ST_DOT:
    case ST_LEAD_DOT_DIGITS:
        return "Malformed decimal '" + lexeme + "'. A decimal point must have digits on both sides.";
    case ST_STR_OPEN:
        return "Unterminated string literal.";
    case ST_CHAR_OPEN:
        return "Unterminated character literal.";
    case ST_BLOCK_COMMENT_BODY:
        return "Unterminated multi-line comment.";
    }
    return "Unrecognized lexical error.";
}

// Rules the DFA cannot express (length and value limits, character literal content).
// Checked on the lexeme after the DFA has matched it. Returns "" when the lexeme is fine.
string checkLexemeRules(const string &type, const string &lexeme)
{
    if (type == "IDENTIFIER" && (int)lexeme.size() > MAX_IDENTIFIER_LENGTH)
        return "Invalid identifier '" + lexeme + "'. Identifiers cannot exceed 32 characters.";

    if (type == "INTEGER_LITERAL")
    {
        long long integerValue = 0;
        for (size_t digitIndex = 0; digitIndex < lexeme.size(); digitIndex++)
        {
            integerValue = integerValue * 10 + (lexeme[digitIndex] - '0');
            if (integerValue > MAX_INTEGER_VALUE)
                return "Malformed integer '" + lexeme + "'. The value is outside the integer range.";
        }
    }

    if (type == "CHAR_LITERAL")
    {
        bool holdsOneLetterOrDigit = (lexeme.size() == 3) && isLetterOrDigit(lexeme[1]);
        if (!holdsOneLetterOrDigit)
            return "Invalid character literal " + lexeme + ". It must contain exactly one letter or digit.";
    }

    return "";
}

// Table-filling helpers.
void setRange(int fromState, char lowChar, char highChar, int toState)
{
    for (int charCode = (unsigned char)lowChar; charCode <= (unsigned char)highChar; charCode++)
        transitionTable[fromState][charCode] = toState;
}

void setLetters(int fromState, int toState)
{
    setRange(fromState, 'a', 'z', toState);
    setRange(fromState, 'A', 'Z', toState);
}

void setAllChars(int fromState, int toState)
{
    for (int charCode = 0; charCode < NUM_CHARS; charCode++)
        transitionTable[fromState][charCode] = toState;
}

// ---------------------------------------------------------------------
// ALGORITHM: table-driven DFA construction.
// transitionTable[state][character] holds the next state, or DEAD.
// ---------------------------------------------------------------------
void initTransitionTable()
{
    for (int stateIndex = 0; stateIndex < NUM_STATES; stateIndex++)
        for (int charCode = 0; charCode < NUM_CHARS; charCode++)
            transitionTable[stateIndex][charCode] = DEAD;

    // Identifiers: [A-Za-z][A-Za-z0-9]*
    setLetters(ST_START, ST_ID);
    setLetters(ST_ID, ST_ID);
    setRange(ST_ID, '0', '9', ST_ID);

    // Invalid identifiers: '_' anywhere, or digits followed by letters.
    // One error lexeme is consumed so a single mistake gives a single message.
    transitionTable[ST_START]['_'] = ST_BAD_ID;
    transitionTable[ST_ID]['_'] = ST_BAD_ID;
    setLetters(ST_NUM, ST_BAD_ID);
    transitionTable[ST_NUM]['_'] = ST_BAD_ID;
    setLetters(ST_BAD_ID, ST_BAD_ID);
    setRange(ST_BAD_ID, '0', '9', ST_BAD_ID);
    transitionTable[ST_BAD_ID]['_'] = ST_BAD_ID;

    // Integer literal [0-9]+ and decimal literal [0-9]+\.[0-9]+
    setRange(ST_START, '0', '9', ST_NUM);
    setRange(ST_NUM, '0', '9', ST_NUM);
    transitionTable[ST_NUM]['.'] = ST_DOT;
    setRange(ST_DOT, '0', '9', ST_DECIMAL);
    setRange(ST_DECIMAL, '0', '9', ST_DECIMAL);

    // ".5" is malformed; a lone '.' is an invalid character (no accepting state reached)
    transitionTable[ST_START]['.'] = ST_LEAD_DOT;
    setRange(ST_LEAD_DOT, '0', '9', ST_LEAD_DOT_DIGITS);
    setRange(ST_LEAD_DOT_DIGITS, '0', '9', ST_LEAD_DOT_DIGITS);

    // String literal: any character except '"' and newline, closed by '"'
    transitionTable[ST_START]['"'] = ST_STR_OPEN;
    setAllChars(ST_STR_OPEN, ST_STR_OPEN);
    transitionTable[ST_STR_OPEN]['\n'] = DEAD;
    transitionTable[ST_STR_OPEN]['"'] = ST_STRING;

    // Character literal: any character except '\'' and newline, closed by '\''
    // (exactly one letter or digit is verified by checkLexemeRules)
    transitionTable[ST_START]['\''] = ST_CHAR_OPEN;
    setAllChars(ST_CHAR_OPEN, ST_CHAR_OPEN);
    transitionTable[ST_CHAR_OPEN]['\n'] = DEAD;
    transitionTable[ST_CHAR_OPEN]['\''] = ST_CHAR;

    // Relational and assignment
    transitionTable[ST_START]['<'] = ST_LT;
    transitionTable[ST_LT]['='] = ST_LE;
    transitionTable[ST_START]['>'] = ST_GT;
    transitionTable[ST_GT]['='] = ST_GE;
    transitionTable[ST_START][':'] = ST_ASSIGN;

    // Logical symbols
    transitionTable[ST_START]['&'] = ST_AMPERSAND;
    transitionTable[ST_START]['|'] = ST_PIPE;
    transitionTable[ST_START]['~'] = ST_TILDE;

    // Arithmetic
    transitionTable[ST_START]['+'] = ST_ADD;
    transitionTable[ST_START]['-'] = ST_SUB;
    transitionTable[ST_START]['*'] = ST_MUL;
    transitionTable[ST_START]['/'] = ST_DIV;
    transitionTable[ST_START]['%'] = ST_MOD;

    // Delimiters
    transitionTable[ST_START]['('] = ST_LPAREN;
    transitionTable[ST_START][')'] = ST_RPAREN;
    transitionTable[ST_START]['['] = ST_LBRACKET;
    transitionTable[ST_START][']'] = ST_RBRACKET;
    transitionTable[ST_START][','] = ST_COMMA;

    // Single-line comment: "<#" (longest match beats "<") up to the newline
    transitionTable[ST_LT]['#'] = ST_LINE_COMMENT;
    setAllChars(ST_LINE_COMMENT, ST_LINE_COMMENT);
    transitionTable[ST_LINE_COMMENT]['\n'] = DEAD;

    // Multi-line comment: '#' up to the next '#', newlines allowed inside
    transitionTable[ST_START]['#'] = ST_BLOCK_COMMENT_BODY;
    setAllChars(ST_BLOCK_COMMENT_BODY, ST_BLOCK_COMMENT_BODY);
    transitionTable[ST_BLOCK_COMMENT_BODY]['#'] = ST_BLOCK_COMMENT_END;

    // Newline is the statement terminator, so it is a token
    transitionTable[ST_START]['\n'] = ST_NEWLINE;

    // Which states accept, and what each one produces.
    tokenName[ST_ID] = "IDENTIFIER";
    tokenName[ST_NUM] = "INTEGER_LITERAL";
    tokenName[ST_DECIMAL] = "DECIMAL_LITERAL";
    tokenName[ST_STRING] = "STRING_LITERAL";
    tokenName[ST_CHAR] = "CHAR_LITERAL";
    tokenName[ST_LT] = "LT";
    tokenName[ST_LE] = "LE";
    tokenName[ST_GT] = "GT";
    tokenName[ST_GE] = "GE";
    tokenName[ST_ASSIGN] = "ASSIGN";
    tokenName[ST_AMPERSAND] = "AND";
    tokenName[ST_PIPE] = "OR";
    tokenName[ST_TILDE] = "NOT";
    tokenName[ST_ADD] = "ADD";
    tokenName[ST_SUB] = "SUB";
    tokenName[ST_MUL] = "MUL";
    tokenName[ST_DIV] = "DIV";
    tokenName[ST_MOD] = "MOD";
    tokenName[ST_LPAREN] = "LPAREN";
    tokenName[ST_RPAREN] = "RPAREN";
    tokenName[ST_LBRACKET] = "LBRACKET";
    tokenName[ST_RBRACKET] = "RBRACKET";
    tokenName[ST_COMMA] = "COMMA";
    tokenName[ST_NEWLINE] = "NEWLINE";

    // Accepting states that never become tokens
    tokenName[ST_LINE_COMMENT] = "COMMENT";
    tokenName[ST_BLOCK_COMMENT_END] = "COMMENT";
    tokenName[ST_BAD_ID] = "ERROR";
    tokenName[ST_DOT] = "ERROR";
    tokenName[ST_LEAD_DOT_DIGITS] = "ERROR";
    tokenName[ST_STR_OPEN] = "ERROR";
    tokenName[ST_CHAR_OPEN] = "ERROR";
    tokenName[ST_BLOCK_COMMENT_BODY] = "ERROR";
}

// Spaces, tabs and carriage returns only separate tokens.
// Newline is not skipped here: it is the statement terminator (ST_NEWLINE).
void skipTrivia()
{
    while (lexemeBegin < buffer.size())
    {
        char currentChar = buffer[lexemeBegin];
        if (currentChar == ' ' || currentChar == '\t' || currentChar == '\r')
            lexemeBegin++;
        else
            break;
    }
}

// ---------------------------------------------------------------------
// ALGORITHM: DFA simulation with longest match (maximal munch).
//   1. Start in ST_START at lexemeBegin and move 'forward' through the table.
//   2. Each time the DFA enters an accepting state, remember it (lastAcceptState, lastAcceptPos).
//   3. When the DFA reaches DEAD or the end of input, back up to lastAcceptPos.
//   4. The accepting state decides the outcome: skip (COMMENT), report (ERROR) or return a token.
// ---------------------------------------------------------------------
Token DFASimulator()
{
    while (true)
    {
        skipTrivia();

        if (lexemeBegin >= buffer.size())
            return Token{"EOF", "", currentLine};

        size_t forward = lexemeBegin;
        int state = ST_START;

        int lastAcceptState = DEAD;
        size_t lastAcceptPos = lexemeBegin;

        while (forward < buffer.size())
        {
            int nextState = transitionTable[state][(unsigned char)buffer[forward]];
            if (nextState == DEAD)
                break;

            state = nextState;
            forward++;

            if (!tokenName[state].empty())
            {
                lastAcceptState = state;
                lastAcceptPos = forward;
            }
        }

        // No accepting state was reached: the first character cannot start any token.
        if (lastAcceptState == DEAD)
        {
            reportLexicalError(currentLine, "Invalid character " + describeCharacter(buffer[lexemeBegin]) + ".");
            lexemeBegin++;
            continue;
        }

        string lexeme = buffer.substr(lexemeBegin, lastAcceptPos - lexemeBegin);
        string type = tokenName[lastAcceptState];
        int tokenLine = currentLine;

        lexemeBegin = lastAcceptPos;
        currentLine += countNewlines(lexeme); // only NEWLINE and multi-line comments contain '\n'

        if (type == "COMMENT")
            continue;

        if (type == "ERROR")
        {
            reportLexicalError(tokenLine, lexicalErrorMessage(lastAcceptState, lexeme));
            continue;
        }

        if (type == "IDENTIFIER")
            type = lookupKeyword(lexeme);

        string ruleViolation = checkLexemeRules(type, lexeme);
        if (ruleViolation != "")
        {
            reportLexicalError(tokenLine, ruleViolation);
            continue;
        }

        // Blank lines and comment-only lines collapse: never return two NEWLINE tokens in a row.
        if (type == "NEWLINE" && previousTokenType == "NEWLINE")
            continue;

        previousTokenType = type;
        return Token{type, lexeme, tokenLine};
    }
}

// ALGORITHM: linear search for a lexeme already stored in the symbol table.
bool alreadyInSymbolTable(const string &lexeme, Token symbolTable[], int count)
{
    for (int entryIndex = 0; entryIndex < count; entryIndex++)
        if (symbolTable[entryIndex].lexeme == lexeme)
            return true;
    return false;
}

int main(int argc, char *argv[])
{
    if (argc < 2)
    {
        cerr << "Usage: " << argv[0] << " <input_file>" << endl;
        return 1;
    }

    ifstream inputFile(argv[1]);
    if (!inputFile)
    {
        cerr << "Error: cannot open input file '" << argv[1] << "'" << endl;
        return 1;
    }

    char nextChar;
    while (inputFile.get(nextChar))
        buffer.push_back(nextChar);
    inputFile.close();

    initTransitionTable();

    size_t capacity = buffer.size() + 1;
    Token *allTokens = new Token[capacity];
    int allTokensCount = 0;
    Token *symbolTable = new Token[capacity];
    int symbolTableCount = 0;

    Token tok = DFASimulator();
    while (tok.type != "EOF")
    {
        allTokens[allTokensCount++] = tok;
        if (tok.type != "NEWLINE" && !alreadyInSymbolTable(tok.lexeme, symbolTable, symbolTableCount))
            symbolTable[symbolTableCount++] = tok;
        tok = DFASimulator();
    }

    ofstream outputFile("output.txt");
    outputFile << "Token List\n==========\n";
    for (int tokenIndex = 0; tokenIndex < allTokensCount; tokenIndex++)
    {
        string shownLexeme = (allTokens[tokenIndex].type == "NEWLINE") ? "\\n" : allTokens[tokenIndex].lexeme;
        outputFile << "<" << allTokens[tokenIndex].type << ", " << shownLexeme << "> " << allTokens[tokenIndex].line << "\n";
    }
    outputFile.close();

    ofstream symTableFile("symboltable.txt");
    symTableFile << "Symbol Table\n============\n";
    symTableFile << "SR#, Lexeme, Token Type\n";
    for (int entryIndex = 0; entryIndex < symbolTableCount; entryIndex++)
        symTableFile << (entryIndex + 1) << ", " << symbolTable[entryIndex].lexeme << ", " << symbolTable[entryIndex].type << "\n";
    symTableFile.close();

    cout << "Lexical analysis complete: " << allTokensCount << " tokens -> output.txt, "
         << symbolTableCount << " symbols -> symboltable.txt, "
         << lexicalErrorCount << " lexical errors" << endl;

    delete[] allTokens;
    delete[] symbolTable;
    return 0;
}
