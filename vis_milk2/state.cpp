/*
  LICENSE
  -------
Copyright 2005-2013 Nullsoft, Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright notice,
    this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution.

  * Neither the name of Nullsoft nor the names of its contributors may be used to
    endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER
IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#include "state.h"
#include "preset_code_reader.h"
#include "support.h"
#include "../ns-eel2-shim/ns-eel.h" //Use projectM-eval library. Thanks, Kai Blaschke (CodAv)!
#include "plugin.h"
#include "utility.h"
#include <windows.h>
#include <locale.h>
#include "resource.h"
#include <vector>
#include <assert.h>
#include <ctime>
#include <string>
#include <string_view>
#include <cctype>
#include "wasabi.h"
#include "AMDDetection.h"

extern CPlugin g_plugin;		// declared in main.cpp

#define FRAND ((rand() % 7381)/7380.0f)

static int NormalizeTextureWrap(int mode)
{
    return mode >= -1 && mode <= 2 ? mode : -1;
}


// projectM-eval's native API reports the source line and column that the
// ns-eel2 compatibility shim does not include in its legacy error getter.
struct projectm_eval_context;
extern "C" const char* projectm_eval_get_error(projectm_eval_context* ctx, int* line, int* column);

namespace
{
struct EvalFunctionInfo { const char* name; int argumentCount; };

// Built-ins documented by the projectM-eval/Milkdrop expression syntax.
static const EvalFunctionInfo kEvalFunctions[] =
{
	{ "above", 2 }, { "abs", 1 }, { "acos", 1 }, { "asin", 1 },
	{ "assign", 2 }, { "atan", 1 }, { "atan2", 2 }, { "band", 2 },
	{ "below", 2 }, { "bnot", 1 }, { "bor", 2 }, { "ceil", 1 },
	{ "cos", 1 }, { "equal", 2 }, { "exec2", 2 }, { "exec3", 3 },
	{ "exp", 1 }, { "floor", 1 }, { "freembuf", 1 }, { "gmegabuf", 1 },
	{ "if", 3 }, { "int", 1 }, { "invsqrt", 1 }, { "log", 1 },
	{ "log10", 1 }, { "loop", 2 }, { "max", 2 }, { "megabuf", 1 },
	{ "memcpy", 3 }, { "memset", 3 }, { "min", 2 }, { "pow", 2 },
	{ "rand", 1 }, { "sigmoid", 2 }, { "sign", 1 }, { "sin", 1 },
	{ "sqr", 1 }, { "sqrt", 1 }, { "tan", 1 }, { "while", 1 }
};

static bool IsIdentifierStart(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool IsIdentifierChar(char c)
{
	return IsIdentifierStart(c) || (c >= '0' && c <= '9');
}

static std::string LowercaseAscii(const std::string& value)
{
	std::string result(value);
	for (size_t i = 0; i < result.size(); ++i)
		result[i] = (char)std::tolower((unsigned char)result[i]);
	return result;
}

static bool GetBuiltinFunctionArity(const std::string& name, int* argumentCount)
{
	const std::string lowered = LowercaseAscii(name);
	for (size_t i = 0; i < sizeof(kEvalFunctions) / sizeof(kEvalFunctions[0]); ++i)
	{
		if (lowered == kEvalFunctions[i].name)
		{
			if (argumentCount) *argumentCount = kEvalFunctions[i].argumentCount;
			return true;
		}
	}
	return false;
}

static int CountCallArguments(const std::string& source, size_t openParen, size_t closeParen);

static bool FindUserFunctionArity(const std::string& source, const std::string& name, int* argumentCount)
{
	const std::string loweredSource = LowercaseAscii(source);
	const std::string loweredName = LowercaseAscii(name);
	size_t searchFrom = 0;
	while ((searchFrom = loweredSource.find("function", searchFrom)) != std::string::npos)
	{
		if ((searchFrom == 0 || !IsIdentifierChar(loweredSource[searchFrom - 1])) &&
			(searchFrom + 8 >= loweredSource.size() || !IsIdentifierChar(loweredSource[searchFrom + 8])))
		{
			size_t nameStart = searchFrom + 8;
			while (nameStart < loweredSource.size() && std::isspace((unsigned char)loweredSource[nameStart])) ++nameStart;
			size_t nameEnd = nameStart;
			while (nameEnd < loweredSource.size() && IsIdentifierChar(loweredSource[nameEnd])) ++nameEnd;
			if (nameEnd > nameStart && loweredSource.compare(nameStart, nameEnd - nameStart, loweredName) == 0)
			{
				size_t openParen = nameEnd;
				while (openParen < loweredSource.size() && std::isspace((unsigned char)loweredSource[openParen])) ++openParen;
				if (openParen < loweredSource.size() && loweredSource[openParen] == '(')
				{
					int depth = 1;
					size_t closeParen = openParen + 1;
					for (; closeParen < loweredSource.size() && depth > 0; ++closeParen)
					{
						if (loweredSource[closeParen] == '(') ++depth;
						else if (loweredSource[closeParen] == ')') --depth;
					}
					if (depth == 0)
					{
						if (argumentCount) *argumentCount = CountCallArguments(loweredSource, openParen, closeParen - 1);
						return true;
					}
				}
				return true;
			}
		}
		searchFrom += 8;
	}
	return false;
}

static int CountCallArguments(const std::string& source, size_t openParen, size_t closeParen)
{
	if (openParen + 1 >= closeParen) return 0;
	int parenDepth = 0, bracketDepth = 0, count = 0;
	bool hasContent = false;
	for (size_t i = openParen + 1; i < closeParen; ++i)
	{
		const char c = source[i];
		if (c == '(') ++parenDepth;
		else if (c == ')' && parenDepth > 0) --parenDepth;
		else if (c == '[') ++bracketDepth;
		else if (c == ']' && bracketDepth > 0) --bracketDepth;
		else if (c == ',' && parenDepth == 0 && bracketDepth == 0)
		{
			++count;
			hasContent = false;
			continue;
		}
		if (!std::isspace((unsigned char)c)) hasContent = true;
	}
	return hasContent ? count + 1 : count;
}

struct EvalCallSite
{
	std::string name;
	size_t nameStart;
	size_t openParen;
	size_t closeParen;
	int argumentCount;
};

static bool FindCallAtOffset(const std::string& source, size_t offset, EvalCallSite* result)
{
	bool found = false;
	size_t bestSpan = (size_t)-1;
	for (size_t i = 0; i < source.size(); )
	{
		if (!IsIdentifierStart(source[i])) { ++i; continue; }
		const size_t nameStart = i++;
		if (nameStart > offset) break;
		while (i < source.size() && IsIdentifierChar(source[i])) ++i;
		const size_t nameEnd = i;
		size_t openParen = i;
		while (openParen < source.size() && std::isspace((unsigned char)source[openParen])) ++openParen;
		if (openParen >= source.size() || source[openParen] != '(') continue;

		int depth = 1;
		size_t closeParen = source.size();
		for (size_t j = openParen + 1; j < source.size(); ++j)
		{
			if (source[j] == '(') ++depth;
			else if (source[j] == ')' && --depth == 0) { closeParen = j; break; }
		}
		if (offset >= nameStart && offset <= closeParen + (closeParen < source.size() ? 1 : 0) && closeParen - nameStart < bestSpan)
		{
			result->name = source.substr(nameStart, nameEnd - nameStart);
			result->nameStart = nameStart;
			result->openParen = openParen;
			result->closeParen = closeParen;
			result->argumentCount = CountCallArguments(source, openParen, closeParen);
			bestSpan = closeParen - nameStart;
			found = true;
		}
	}
	return found;
}

static bool FindFunctionUsedAsVariable(const std::string& source, size_t offset, std::string* functionName, size_t* functionStart)
{
	for (size_t i = 0; i < source.size(); )
	{
		if (!IsIdentifierStart(source[i])) { ++i; continue; }
		const size_t start = i++;
		while (i < source.size() && IsIdentifierChar(source[i])) ++i;
		const size_t end = i;
		const std::string name = source.substr(start, end - start);
	// Only built-ins are reserved as variable names in this evaluator. Checking
	// user-defined declarations here would require rescanning the full source
	// for every token on malformed, potentially large preset code.
	if (!GetBuiltinFunctionArity(name, NULL)) continue;

		size_t next = end;
		while (next < source.size() && std::isspace((unsigned char)source[next])) ++next;
		const bool assignedTo = next < source.size() &&
			(source[next] == '=' || (next + 1 < source.size() &&
			 ((source[next] == '+' || source[next] == '-' || source[next] == '*' || source[next] == '/' || source[next] == '%' || source[next] == '^' || source[next] == '&' || source[next] == '|') && source[next + 1] == '=')));
		const bool called = next < source.size() && source[next] == '(';
		size_t prev = start;
		while (prev > 0 && std::isspace((unsigned char)source[prev - 1])) --prev;
		const char previousChar = prev > 0 ? source[prev - 1] : 0;
		const bool bareFunctionValue = !called && !assignedTo &&
			(previousChar == 0 || previousChar == '=' || previousChar == ',' || previousChar == '(' || previousChar == ';' ||
			 previousChar == '+' || previousChar == '-' || previousChar == '*' || previousChar == '/' || previousChar == '^');
		if ((assignedTo || bareFunctionValue) && offset + 2 >= start && offset <= next + 2)
		{
			*functionName = name;
			*functionStart = start;
			return true;
		}
	}
	return false;
}

static bool FindUnclosedDelimiter(const std::string& source, char* expectedClosing)
{
	std::vector<char> delimiters;
	bool mismatchedClosing = false;
	for (size_t i = 0; i < source.size(); ++i)
	{
		if (source[i] == '$' && i + 2 < source.size() && source[i + 1] == '\'')
		{
			i += 2;
			if (i + 1 < source.size() && source[i + 1] == '\'') ++i;
			continue;
		}
		if (source[i] == '(' || source[i] == '[') delimiters.push_back(source[i]);
		else if (source[i] == ')' || source[i] == ']')
		{
			if (!delimiters.empty() && ((source[i] == ')' && delimiters.back() == '(') || (source[i] == ']' && delimiters.back() == '[')))
				delimiters.pop_back();
			else
				mismatchedClosing = true;
		}
	}
	if (delimiters.empty() || mismatchedClosing) return false;
	*expectedClosing = delimiters.back() == '(' ? ')' : ']';
	return true;
}

static std::wstring NarrowToWide(const std::string& text, UINT codePage)
{
	if (text.empty()) return std::wstring();
	const int required = MultiByteToWideChar(codePage, 0, text.c_str(), (int)text.size(), NULL, 0);
	if (required <= 0) return std::wstring(text.begin(), text.end());
	std::wstring wide((size_t)required, L'\0');
	MultiByteToWideChar(codePage, 0, text.c_str(), (int)text.size(), &wide[0], required);
	return wide;
}

static std::string GetLineAt(const std::string& source, int lineNumber)
{
	if (lineNumber < 1) return std::string();
	size_t start = 0;
	for (int line = 1; line < lineNumber; ++line)
	{
		const size_t lineFeed = source.find_first_of(std::string("\n") + (char)LINEFEED_CONTROL_CHAR, start);
		if (lineFeed == std::string::npos) return std::string();
		start = lineFeed + 1;
	}
	size_t end = source.find_first_of(std::string("\n") + (char)LINEFEED_CONTROL_CHAR, start);
	if (end == std::string::npos) end = source.size();
	return source.substr(start, end - start);
}

static size_t GetOffsetForLineColumn(const std::string& source, int lineNumber, int columnNumber)
{
	size_t offset = 0;
	for (int line = 1; line < lineNumber; ++line)
	{
		const size_t lineFeed = source.find('\n', offset);
		if (lineFeed == std::string::npos) return source.size();
		offset = lineFeed + 1;
	}
	const size_t requested = offset + (size_t)(columnNumber > 0 ? columnNumber - 1 : 0);
	return requested < source.size() ? requested : source.size();
}

// MilkDrop removes line comments and internal row separators completely. In
// particular, a comment-only row must not introduce spaces between identifiers
// continued across numbered rows ("zm" + "nx" becomes "zmnx"). Keep the
// original offsets alongside the exact compiler input for diagnostics.
static void PrepareExpressionSource(const char* source, char* destination,
	std::vector<size_t>* positions = NULL)
{
	size_t output = 0;
	bool lineComment = false, blockComment = false, hasCode = false;
	auto append = [&](char value, size_t originalOffset) {
		if (destination) destination[output] = value;
		if (positions) positions->push_back(originalOffset);
		++output;
	};
	size_t i = 0;
	for (; source && source[i]; ++i)
	{
		const char value = source[i];
		if (lineComment)
		{
			if (value == LINEFEED_CONTROL_CHAR || value == '\n') lineComment = false;
			continue;
		}
		if (blockComment)
		{
			if (value != LINEFEED_CONTROL_CHAR) append(' ', i);
			if (value == '*' && source[i + 1] == '/')
			{
				append(' ', ++i);
				blockComment = false;
			}
			continue;
		}
		if ((value == '/' && source[i + 1] == '/') || (value == '\\' && source[i + 1] == '\\'))
		{
			lineComment = true;
			++i;
			continue;
		}
		if (value == '/' && source[i + 1] == '*')
		{
			append(' ', i);
			append(' ', ++i);
			blockComment = true;
			continue;
		}
		if (value == LINEFEED_CONTROL_CHAR) continue;
		append(value, i);
		if (!std::isspace((unsigned char)value)) hasCode = true;
	}
	if (!hasCode)
	{
		output = 0;
		if (positions) positions->clear();
	}
	if (destination) destination[output] = 0;
	if (positions) positions->push_back(i); // Also map end-of-input errors.
}

static size_t GetOriginalOffsetForCompiledOffset(const char* originalCode, size_t compiledOffset)
{
	std::vector<size_t> positions;
	PrepareExpressionSource(originalCode, NULL, &positions);
	return positions[compiledOffset < positions.size() ? compiledOffset : positions.size() - 1];
}

static bool FindMissingSemicolon(const std::string& source, size_t errorOffset, size_t* statementStart)
{
	// Only classify a failed parse at a new top-level assignment. Existing
	// whitespace may separate two statements; joined identifiers and omitted
	// final semicolons remain entirely up to the evaluator.
	int depth = 0;
	size_t previousTokenStart = 0;
	bool previousCanEndExpression = false;
	for (size_t i = 0; i < source.size(); )
	{
		const char c = source[i];
		if (std::isspace((unsigned char)c)) { ++i; continue; }
		if (c == '$' && i + 2 < source.size() && source[i + 1] == '\'')
		{
			previousTokenStart = i;
			i += 3;
			if (i < source.size() && source[i] == '\'') ++i;
			previousCanEndExpression = true;
			continue;
		}
		if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < source.size() &&
			source[i + 1] >= '0' && source[i + 1] <= '9'))
		{
			previousTokenStart = i;
			while (i < source.size() && source[i] >= '0' && source[i] <= '9') ++i;
			if (i < source.size() && source[i] == '.')
			{
				++i;
				while (i < source.size() && source[i] >= '0' && source[i] <= '9') ++i;
			}
			if (i < source.size() && (source[i] == 'e' || source[i] == 'E'))
			{
				size_t exponent = i + 1;
				if (exponent < source.size() && (source[exponent] == '+' || source[exponent] == '-')) ++exponent;
				const size_t digits = exponent;
				while (exponent < source.size() && source[exponent] >= '0' && source[exponent] <= '9') ++exponent;
				if (exponent > digits) i = exponent;
			}
			previousCanEndExpression = true;
			continue;
		}
		if (c == '(' || c == '[') ++depth;
		else if (c == ')' || c == ']') --depth;
		if (!IsIdentifierStart(c))
		{
			previousTokenStart = i++;
			previousCanEndExpression = c == ')' || c == ']';
			continue;
		}
		const size_t start = i++;
		while (i < source.size() && IsIdentifierChar(source[i])) ++i;
		const size_t precedingToken = previousTokenStart;
		const bool followsExpression = previousCanEndExpression;
		previousTokenStart = start;
		previousCanEndExpression = true;
		if (depth != 0 || !followsExpression) continue;

		size_t next = i;
		while (next < source.size() && std::isspace((unsigned char)source[next])) ++next;
		if (next >= source.size() || source[next] != '=' ||
			(next + 1 < source.size() && source[next + 1] == '=')) continue;

		// Evaluator versions can locate an unexpected VAR at the preceding
		// token, the gap, or VAR itself. Include the whole preceding token:
		// integer/decimal literals may contain more than one character.
		if (errorOffset < precedingToken || errorOffset > i) continue;
		*statementStart = start;
		return true;
	}
	return false;
}

static std::wstring BuildExpressionCompileError(const wchar_t* presetName, const char* section,
	const char* originalCode, const char* compiledCode, NSEEL_VMCTX evalContext)
{
	int line = 1, column = 1;
	const char* compilerError = projectm_eval_get_error(reinterpret_cast<projectm_eval_context*>(evalContext), &line, &column);
	const std::string source = compiledCode ? compiledCode : "";
	if (line < 1) line = 1;
	if (column < 1) column = 1;
	const size_t errorOffset = GetOffsetForLineColumn(source, line, column);

	std::string reason;
	std::string functionName;
	size_t functionStart = errorOffset;
	size_t statementStart = errorOffset;
	size_t missingSemicolonEnd = 0;
	if (compilerError && std::string(compilerError).find("unexpected VAR") != std::string::npos &&
		FindMissingSemicolon(source, errorOffset, &statementStart))
	{
		reason = "missing semicolon";
		missingSemicolonEnd = statementStart;
		while (missingSemicolonEnd && std::isspace((unsigned char)source[missingSemicolonEnd - 1]))
			--missingSemicolonEnd;
	}
	else if (FindFunctionUsedAsVariable(source, errorOffset, &functionName, &functionStart))
	{
		reason = "'" + functionName + "' is a function, not a variable";
		line = 1;
		for (size_t i = 0; i < functionStart; ++i) if (source[i] == '\n') ++line;
		const size_t lineFeed = source.rfind('\n', functionStart);
		column = (int)(functionStart - (lineFeed == std::string::npos ? 0 : lineFeed + 1)) + 1;
	}
	else
	{
		EvalCallSite call;
		if (FindCallAtOffset(source, errorOffset, &call))
		{
			int expectedArguments = 0;
			const bool known = GetBuiltinFunctionArity(call.name, &expectedArguments) ||
				FindUserFunctionArity(source, call.name, &expectedArguments);
			char unmatchedDelimiter = 0;
			if (known && call.argumentCount != expectedArguments && call.closeParen < source.size() &&
				!FindUnclosedDelimiter(source, &unmatchedDelimiter))
			{
				reason = "function '" + call.name + "' expects " + std::to_string(expectedArguments) +
					(expectedArguments == 1 ? " parameter, got " : " parameters, got ") + std::to_string(call.argumentCount);
				functionStart = call.closeParen;
				line = 1;
				for (size_t i = 0; i < functionStart; ++i) if (source[i] == '\n') ++line;
				const size_t lineFeed = source.rfind('\n', functionStart);
				column = (int)(functionStart - (lineFeed == std::string::npos ? 0 : lineFeed + 1)) + 1;
			}
			if (reason.empty() && !known)
			{
				reason = "function '" + call.name + "' is undefined";
				functionStart = call.nameStart;
				line = 1;
				for (size_t i = 0; i < functionStart; ++i) if (source[i] == '\n') ++line;
				const size_t lineFeed = source.rfind('\n', functionStart);
				column = (int)(functionStart - (lineFeed == std::string::npos ? 0 : lineFeed + 1)) + 1;
			}
		}
	}

	char expectedClosing = 0;
	if (reason.empty() && FindUnclosedDelimiter(source, &expectedClosing))
		reason = std::string("missing closing '") + expectedClosing + "'";
	if (reason.empty() && compilerError && compilerError[0]) reason = compilerError;
	if (reason.empty()) reason = "syntax error";

	// Compilation removes MilkDrop's internal line separators to retain legacy
	// parsing behavior. Map the compiler's flattened position back to the source
	// line for a useful diagnostic.
	const char* diagnosticSource = originalCode ? originalCode : "";
	// For a missing separator, map the final character of the preceding
	// expression and advance once. Mapping its end directly would select the
	// next row after removed line separators, comments and blank rows.
	const size_t originalOffset = missingSemicolonEnd
		? GetOriginalOffsetForCompiledOffset(diagnosticSource, missingSemicolonEnd - 1) + 1
		: GetOriginalOffsetForCompiledOffset(diagnosticSource, GetOffsetForLineColumn(source, line, column));
	line = 1;
	size_t lineStart = 0;
	for (size_t i = 0; i < originalOffset && diagnosticSource[i]; ++i)
	{
		if (diagnosticSource[i] == LINEFEED_CONTROL_CHAR || diagnosticSource[i] == '\n')
		{
			++line;
			lineStart = i + 1;
		}
	}
	column = (int)(originalOffset - lineStart) + 1;
	std::string sourceLine = GetLineAt(diagnosticSource, line);
	if (sourceLine.empty()) sourceLine = GetLineAt(source, 1);
	size_t marker = (size_t)(column > 0 ? column - 1 : 0);
	if (marker > sourceLine.size()) marker = sourceLine.size();
	sourceLine.insert(marker, "<!>");

	return L"warning: preset \"" + g_plugin.GetPresetDisplayName(presetName ? presetName : L"") + L"\": error in '" +
		NarrowToWide(section ? section : "expression", CP_ACP) + L"' code - in line " +
		std::to_wstring(line) + L", column " + std::to_wstring(column) + L": " +
		NarrowToWide(reason, CP_ACP) + L": " + NarrowToWide(sourceLine, CP_ACP);
}
}



// These are intended to replace GetPrivateProfileInt/FloatString, which are very slow
//  for large files (they always start from the top).  (really slow - some preset loads
//  were taking 90 ms because of these!)
// The trick here is that we assume the file will be ordered correctly.  If not - if
//  the next line doesn't have the expected token - we rescan from the top.  If the line
//  is never found, we use the default value, and leave MyGetPos untouched.

typedef std::vector<std::string> VarNameList;
typedef std::vector<int> IntList;


// Preset imports can happen on the render thread and the shader-precache
// worker at the same time. Keep the fast-reader cache local to each thread;
// its file pointer and line-index vectors must never be shared across imports.
thread_local FILE* fLastFilePtr = NULL;
static std::mutex g_presetImportMutex;
void GetFast_CLEAR() { fLastFilePtr = NULL; }
bool _GetLineByName(FILE* f, const char* szVarName, char* szRet, int nMaxRetChars)
{
    // lines in the file look like this:  szVarName=szRet
    //                               OR:  szVarName szRet
    // the part of the line after the '=' sign (or space) goes into szRet.
    // szVarName can't have any spaces in it.

    static thread_local int MyLineNum = 0;
    static thread_local VarNameList line_varName;
    static thread_local IntList     line_value_bytepos;

    if (f != fLastFilePtr)
    {
        fLastFilePtr = f;
        MyLineNum = 0;
        line_varName.clear();
        line_value_bytepos.clear();

        // start from beginning of file
        fseek(f, 0, SEEK_SET);

        // scan each line in the file for "szVarName=value" pairs, and store info about them.
        #define MAX_VARNAME_LEN 128
        char szThisLineVarName[MAX_VARNAME_LEN];
        while (1)
        {
            char ch;
            int pos = 0;
            do
            {
                ch = fgetc(f);
                if (pos < MAX_VARNAME_LEN-3)
                    szThisLineVarName[pos++] = ch;
            }
            while ( ch != '\r' &&
                    ch != '\n' &&
                    ch != ' '  &&
                    ch != '='  &&
                    ch != EOF );
            if (ch == EOF)
                break;

            if (ch == '=' || ch == ' ')
            {
                szThisLineVarName[pos-1] = 0;  // replace '=' with a null char.
                int bytepos = ftell(f);

                //add an entry
                line_varName.push_back(szThisLineVarName);
                line_value_bytepos.push_back( bytepos );

                // eat chars up to linefeed or EOF
                /*
                do
                {
                    ch = fgetc(f);
                }
                while (ch != '\r' && ch != '\n' && ch != EOF);
                */
                fgets(szRet, nMaxRetChars-3, f);  // reads chars up til the next linefeed.
            }
            if (ch == EOF)
                break;

            // eat any extra linefeed chars.
            do
            {
                ch = fgetc(f);
            }
            while ((ch == '\r' || ch == '\n') && ch != EOF);
            if (ch == EOF)
                break;

            // back up one char
            fseek(f, -1, SEEK_CUR);

            // on to next line...
        }
    }

    // if current line isn't the one, check all the others...
    if (MyLineNum < 0 || (size_t)MyLineNum >= line_varName.size() || strcmp(line_varName[MyLineNum].c_str(), szVarName) != 0)
    {
        int N = line_varName.size();
        for (int i=0; i<N; i++)
            if (strcmp(line_varName[i].c_str(), szVarName) == 0)
            {
                MyLineNum = i;
                break;
            }

        // otherwise, szVarName not found in the file!
        if (i==N)
            return false;
    }

    fseek(f, line_value_bytepos[MyLineNum], SEEK_SET);

    // now we know that we found and ate the '=' sign; return rest of the line.
    int nChars = 0;
    int pos = 0;
    while (pos < nMaxRetChars-3)
    {
        char ch = fgetc(f);
        if (ch == '\r' || ch == '\n' || ch==EOF)
            break;
        szRet[pos++] = ch;
    };
    szRet[pos] = 0;
    //fgets(szRet, nMaxRetChars-3, f);  // reads chars up til the next linefeed.  NAH - it also copies in the linefeed char...

    // move to next line
    MyLineNum++;
    //fseek(f, line_value_bytepos[MyLineNum], SEEK_SET);

    return true;
}

int GetFastInt   (const char* szVarName, int   def, FILE* f)
{
    char buf[256];
    if (!_GetLineByName(f, szVarName, buf, 255))
        return def;
    int ret;
    if (sscanf(buf, "%d", &ret)==1)
        return ret;
    return def;
}

float GetFastFloat (const char* szVarName, float def, FILE* f)
{
    char buf[256];
    if (!_GetLineByName(f, szVarName, buf, 255))
        return def;
    float ret;
    if (_sscanf_l(buf, "%f", g_use_C_locale, &ret)==1)
	{
        return ret;
	}
	return def;
}

void GetFastString(const char* szVarName, const char* szDef, char* szRetLine, int nMaxChars, FILE* f)
{
    if (_GetLineByName(f, szVarName, szRetLine, nMaxChars-1))
        return;
    // otherwise, copy the default string, being careful not to overflow dest buf.
    // (avoid strncpy because it pads with zeroes all the way out to the max size.)
    int x = 0;
    while (szDef[x] && x < nMaxChars)
    {
        szRetLine[x] = szDef[x];
        x++;
    }
    szRetLine[x] = 0;
}

CState::CState()
{
	//Default();

	// this is the list of variables that can be used for a PER-FRAME calculation;
	// it is a SUBSET of the per-vertex calculation variable list.
	wcscpy_s(m_szDesc, L"");
	m_pf_codehandle = NULL;
	m_pp_codehandle = NULL;
	m_pf_eel = NSEEL_VM_alloc();
	m_pv_eel = NSEEL_VM_alloc();
    for (int i=0; i<MAX_CUSTOM_WAVES; i++)
    {
        m_wave[i].m_pf_codehandle = NULL;
        m_wave[i].m_pp_codehandle = NULL;
				m_wave[i].m_pf_eel=NSEEL_VM_alloc();
				m_wave[i].m_pp_eel=NSEEL_VM_alloc();
    }
    for (i=0; i<MAX_CUSTOM_SHAPES; i++)
    {
        m_shape[i].m_pf_codehandle = NULL;
				m_shape[i].m_pf_eel=NSEEL_VM_alloc();
        //m_shape[i].m_pp_codehandle = NULL;
    }
	//RegisterBuiltInVariables();
}

CState::~CState()
{
	FreeVarsAndCode();
	NSEEL_VM_free(m_pf_eel);
	NSEEL_VM_free(m_pv_eel);
	for (int i=0; i<MAX_CUSTOM_WAVES; i++)
	{
		NSEEL_VM_free(m_wave[i].m_pf_eel);
		NSEEL_VM_free(m_wave[i].m_pp_eel);
	}
	for (i=0; i<MAX_CUSTOM_SHAPES; i++)
	{
		NSEEL_VM_free(m_shape[i].m_pf_eel);
	}
}

//--------------------------------------------------------------------------------

void CState::RegisterBuiltInVariables(int flags)
{
    if (flags & RECOMPILE_PRESET_CODE)
    {
	    NSEEL_VM_resetvars(m_pf_eel);
        var_pf_zoom		= NSEEL_VM_regvar(m_pf_eel, "zoom");		// i/o
	    var_pf_zoomexp  = NSEEL_VM_regvar(m_pf_eel, "zoomexp");	// i/o
	    var_pf_rot		= NSEEL_VM_regvar(m_pf_eel, "rot");		// i/o
	    var_pf_warp		= NSEEL_VM_regvar(m_pf_eel, "warp");		// i/o
	    var_pf_cx		= NSEEL_VM_regvar(m_pf_eel, "cx");		// i/o
	    var_pf_cy		= NSEEL_VM_regvar(m_pf_eel, "cy");		// i/o
	    var_pf_dx		= NSEEL_VM_regvar(m_pf_eel, "dx");		// i/o
	    var_pf_dy		= NSEEL_VM_regvar(m_pf_eel, "dy");		// i/o
	    var_pf_sx		= NSEEL_VM_regvar(m_pf_eel, "sx");		// i/o
	    var_pf_sy		= NSEEL_VM_regvar(m_pf_eel, "sy");		// i/o
	    var_pf_time		= NSEEL_VM_regvar(m_pf_eel, "time");		// i
	    var_pf_fps      = NSEEL_VM_regvar(m_pf_eel, "fps");       // i
	    var_pf_bass		= NSEEL_VM_regvar(m_pf_eel, "bass");		// i
	    var_pf_mid		= NSEEL_VM_regvar(m_pf_eel, "mid");		// i
	    var_pf_treb		= NSEEL_VM_regvar(m_pf_eel, "treb");		// i
	    var_pf_bass_att	= NSEEL_VM_regvar(m_pf_eel, "bass_att");	// i
	    var_pf_mid_att	= NSEEL_VM_regvar(m_pf_eel, "mid_att");	// i
	    var_pf_treb_att	= NSEEL_VM_regvar(m_pf_eel, "treb_att");	// i
	    var_pf_frame    = NSEEL_VM_regvar(m_pf_eel, "frame");
	    var_pf_decay	= NSEEL_VM_regvar(m_pf_eel, "decay");
		var_pf_decay_r  = NSEEL_VM_regvar(m_pf_eel, "decay_r");
		var_pf_decay_g  = NSEEL_VM_regvar(m_pf_eel, "decay_g");
		var_pf_decay_b  = NSEEL_VM_regvar(m_pf_eel, "decay_b");
	    var_pf_wave_a	= NSEEL_VM_regvar(m_pf_eel, "wave_a");
	    var_pf_wave_r	= NSEEL_VM_regvar(m_pf_eel, "wave_r");
	    var_pf_wave_g	= NSEEL_VM_regvar(m_pf_eel, "wave_g");
	    var_pf_wave_b	= NSEEL_VM_regvar(m_pf_eel, "wave_b");
	    var_pf_wave_x	= NSEEL_VM_regvar(m_pf_eel, "wave_x");
	    var_pf_wave_y	= NSEEL_VM_regvar(m_pf_eel, "wave_y");
	    var_pf_wave_mystery = NSEEL_VM_regvar(m_pf_eel, "wave_mystery");
	    var_pf_wave_mode = NSEEL_VM_regvar(m_pf_eel, "wave_mode");
        for (int vi=0; vi<NUM_Q_VAR; vi++)
        {
            char buf[16];
            sprintf(buf, "q%d", vi+1);
            var_pf_q[vi] = NSEEL_VM_regvar(m_pf_eel, buf);
        }
        for (int wi = 0; wi < NUM_W_VAR; ++wi)
        {
            char buf[16];
            sprintf(buf, "w%d", wi + 1);
            var_pf_w[wi] = NSEEL_VM_regvar(m_pf_eel, buf);
        }
	    var_pf_progress = NSEEL_VM_regvar(m_pf_eel, "progress");
	    var_pf_ob_size	= NSEEL_VM_regvar(m_pf_eel, "ob_size");
	    var_pf_ob_r		= NSEEL_VM_regvar(m_pf_eel, "ob_r");
	    var_pf_ob_g		= NSEEL_VM_regvar(m_pf_eel, "ob_g");
	    var_pf_ob_b		= NSEEL_VM_regvar(m_pf_eel, "ob_b");
	    var_pf_ob_a		= NSEEL_VM_regvar(m_pf_eel, "ob_a");
	    var_pf_ib_size	= NSEEL_VM_regvar(m_pf_eel, "ib_size");
	    var_pf_ib_r		= NSEEL_VM_regvar(m_pf_eel, "ib_r");
	    var_pf_ib_g		= NSEEL_VM_regvar(m_pf_eel, "ib_g");
	    var_pf_ib_b		= NSEEL_VM_regvar(m_pf_eel, "ib_b");
	    var_pf_ib_a		= NSEEL_VM_regvar(m_pf_eel, "ib_a");
	    var_pf_mv_x		= NSEEL_VM_regvar(m_pf_eel, "mv_x");
	    var_pf_mv_y		= NSEEL_VM_regvar(m_pf_eel, "mv_y");
	    var_pf_mv_dx	= NSEEL_VM_regvar(m_pf_eel, "mv_dx");
	    var_pf_mv_dy	= NSEEL_VM_regvar(m_pf_eel, "mv_dy");
	    var_pf_mv_l		= NSEEL_VM_regvar(m_pf_eel, "mv_l");
	    var_pf_mv_r		= NSEEL_VM_regvar(m_pf_eel, "mv_r");
	    var_pf_mv_g		= NSEEL_VM_regvar(m_pf_eel, "mv_g");
	    var_pf_mv_b		= NSEEL_VM_regvar(m_pf_eel, "mv_b");
	    var_pf_mv_a		= NSEEL_VM_regvar(m_pf_eel, "mv_a");
	    var_pf_monitor  = NSEEL_VM_regvar(m_pf_eel, "monitor");
	    var_pf_monitor2 = NSEEL_VM_regvar(m_pf_eel, "monitor2");
	    var_pf_monitor3 = NSEEL_VM_regvar(m_pf_eel, "monitor3");
	    var_pf_echo_zoom   = NSEEL_VM_regvar(m_pf_eel, "echo_zoom");
	    var_pf_echo_alpha  = NSEEL_VM_regvar(m_pf_eel, "echo_alpha");
	    var_pf_echo_orient = NSEEL_VM_regvar(m_pf_eel, "echo_orient");
        var_pf_wave_usedots  = NSEEL_VM_regvar(m_pf_eel, "wave_usedots");
        var_pf_wave_thick    = NSEEL_VM_regvar(m_pf_eel, "wave_thick");
        var_pf_wave_additive = NSEEL_VM_regvar(m_pf_eel, "wave_additive");
        var_pf_wave_brighten = NSEEL_VM_regvar(m_pf_eel, "wave_brighten");
        var_pf_darken_center = NSEEL_VM_regvar(m_pf_eel, "darken_center");
        var_pf_gamma         = NSEEL_VM_regvar(m_pf_eel, "gamma");
        var_pf_wrap          = NSEEL_VM_regvar(m_pf_eel, "wrap");
        var_pf_x_echo_wrap = NSEEL_VM_regvar(m_pf_eel, "x_echo_wrap");
        var_pf_y_echo_wrap = NSEEL_VM_regvar(m_pf_eel, "y_echo_wrap");
        var_pf_x_wrap_mode = NSEEL_VM_regvar(m_pf_eel, "x_wrap_mode");
        var_pf_y_wrap_mode = NSEEL_VM_regvar(m_pf_eel, "y_wrap_mode");
        var_pf_invert        = NSEEL_VM_regvar(m_pf_eel, "invert");
        var_pf_brighten      = NSEEL_VM_regvar(m_pf_eel, "brighten");
        var_pf_darken        = NSEEL_VM_regvar(m_pf_eel, "darken");
        var_pf_solarize      = NSEEL_VM_regvar(m_pf_eel, "solarize");
        var_pf_meshx         = NSEEL_VM_regvar(m_pf_eel, "meshx");
        var_pf_meshy         = NSEEL_VM_regvar(m_pf_eel, "meshy");
        var_pf_pixelsx       = NSEEL_VM_regvar(m_pf_eel, "pixelsx");
        var_pf_pixelsy       = NSEEL_VM_regvar(m_pf_eel, "pixelsy");
        var_pf_aspectx       = NSEEL_VM_regvar(m_pf_eel, "aspectx");
        var_pf_aspecty       = NSEEL_VM_regvar(m_pf_eel, "aspecty");
		var_pf_mousex        = NSEEL_VM_regvar(m_pf_eel, "mousex");
		var_pf_mousey        = NSEEL_VM_regvar(m_pf_eel, "mousey");
		var_pf_mousedown     = NSEEL_VM_regvar(m_pf_eel, "mousedown");
		var_pf_mouseclick    = NSEEL_VM_regvar(m_pf_eel, "mouseclick");
		var_pf_ctrllt        = NSEEL_VM_regvar(m_pf_eel, "ctrllt");
		var_pf_ctrlrt        = NSEEL_VM_regvar(m_pf_eel, "ctrlrt");
		var_pf_ctrldn        = NSEEL_VM_regvar(m_pf_eel, "ctrldn");
		var_pf_ctrlup        = NSEEL_VM_regvar(m_pf_eel, "ctrlup");
		var_pf_year          = NSEEL_VM_regvar(m_pf_eel, "year");
		var_pf_month         = NSEEL_VM_regvar(m_pf_eel, "month");
		var_pf_day           = NSEEL_VM_regvar(m_pf_eel, "day");
		var_pf_weekday       = NSEEL_VM_regvar(m_pf_eel, "weekday");
		var_pf_hour          = NSEEL_VM_regvar(m_pf_eel, "hour");
		var_pf_minute        = NSEEL_VM_regvar(m_pf_eel, "minute");
		var_pf_second        = NSEEL_VM_regvar(m_pf_eel, "second");
		var_pf_milliseconds  = NSEEL_VM_regvar(m_pf_eel, "milliseconds");
		var_pf_totalseconds  = NSEEL_VM_regvar(m_pf_eel, "totalseconds");
        var_pf_blur1min      = NSEEL_VM_regvar(m_pf_eel, "blur1_min");
        var_pf_blur2min      = NSEEL_VM_regvar(m_pf_eel, "blur2_min");
        var_pf_blur3min      = NSEEL_VM_regvar(m_pf_eel, "blur3_min");
        var_pf_blur1max      = NSEEL_VM_regvar(m_pf_eel, "blur1_max");
        var_pf_blur2max      = NSEEL_VM_regvar(m_pf_eel, "blur2_max");
        var_pf_blur3max      = NSEEL_VM_regvar(m_pf_eel, "blur3_max");
        var_pf_blur1_edge_darken = NSEEL_VM_regvar(m_pf_eel, "blur1_edge_darken");

	    // this is the list of variables that can be used for a PER-VERTEX calculation:
	    // ('vertex' meaning a vertex on the mesh) (as opposed to a once-per-frame calculation)

        NSEEL_VM_resetvars(m_pv_eel);

        var_pv_zoom		= NSEEL_VM_regvar(m_pv_eel, "zoom");		// i/o
	    var_pv_zoomexp  = NSEEL_VM_regvar(m_pv_eel, "zoomexp");	// i/o
	    var_pv_rot		= NSEEL_VM_regvar(m_pv_eel, "rot");		// i/o
	    var_pv_warp		= NSEEL_VM_regvar(m_pv_eel, "warp");		// i/o
	    var_pv_cx		= NSEEL_VM_regvar(m_pv_eel, "cx");		// i/o
	    var_pv_cy		= NSEEL_VM_regvar(m_pv_eel, "cy");		// i/o
	    var_pv_dx		= NSEEL_VM_regvar(m_pv_eel, "dx");		// i/o
	    var_pv_dy		= NSEEL_VM_regvar(m_pv_eel, "dy");		// i/o
	    var_pv_sx		= NSEEL_VM_regvar(m_pv_eel, "sx");		// i/o
	    var_pv_sy		= NSEEL_VM_regvar(m_pv_eel, "sy");		// i/o
	    var_pv_time		= NSEEL_VM_regvar(m_pv_eel, "time");		// i
	    var_pv_fps 		= NSEEL_VM_regvar(m_pv_eel, "fps");		// i
	    var_pv_bass		= NSEEL_VM_regvar(m_pv_eel, "bass");		// i
	    var_pv_mid		= NSEEL_VM_regvar(m_pv_eel, "mid");		// i
	    var_pv_treb		= NSEEL_VM_regvar(m_pv_eel, "treb");		// i
	    var_pv_bass_att	= NSEEL_VM_regvar(m_pv_eel, "bass_att");	// i
	    var_pv_mid_att	= NSEEL_VM_regvar(m_pv_eel, "mid_att");	// i
	    var_pv_treb_att	= NSEEL_VM_regvar(m_pv_eel, "treb_att");	// i
	    var_pv_frame    = NSEEL_VM_regvar(m_pv_eel, "frame");
	    var_pv_x		= NSEEL_VM_regvar(m_pv_eel, "x");			// i
	    var_pv_y		= NSEEL_VM_regvar(m_pv_eel, "y");			// i
	    var_pv_rad		= NSEEL_VM_regvar(m_pv_eel, "rad");		// i
	    var_pv_ang		= NSEEL_VM_regvar(m_pv_eel, "ang");		// i
		var_pv_mousex   = NSEEL_VM_regvar(m_pv_eel, "mousex");		// i
		var_pv_mousey   = NSEEL_VM_regvar(m_pv_eel, "mousey");		// i
		var_pv_mousedown = NSEEL_VM_regvar(m_pv_eel, "mousedown");		// i
		var_pv_mouseclick = NSEEL_VM_regvar(m_pv_eel, "mouseclick");		// i
		var_pv_ctrllt   = NSEEL_VM_regvar(m_pv_eel, "ctrllt");		// i
		var_pv_ctrlrt   = NSEEL_VM_regvar(m_pv_eel, "ctrlrt");		// i
		var_pv_ctrldn   = NSEEL_VM_regvar(m_pv_eel, "ctrldn");		// i
		var_pv_ctrlup   = NSEEL_VM_regvar(m_pv_eel, "ctrlup");		// i
		var_pv_decay_r  = NSEEL_VM_regvar(m_pv_eel, "decay_r");		// i
		var_pv_decay_g  = NSEEL_VM_regvar(m_pv_eel, "decay_g");		// i
		var_pv_decay_b  = NSEEL_VM_regvar(m_pv_eel, "decay_b");		// i
        for (vi=0; vi<NUM_Q_VAR; vi++)
        {
            char buf[16];
            sprintf(buf, "q%d", vi+1);
            var_pv_q[vi] = NSEEL_VM_regvar(m_pv_eel, buf);
        }
        for (int wi = 0; wi < NUM_W_VAR; ++wi)
        {
            char buf[16];
            sprintf(buf, "w%d", wi + 1);
            var_pv_w[wi] = NSEEL_VM_regvar(m_pv_eel, buf);
        }
	    var_pv_progress = NSEEL_VM_regvar(m_pv_eel, "progress");
        var_pv_meshx    = NSEEL_VM_regvar(m_pv_eel, "meshx");
        var_pv_meshy    = NSEEL_VM_regvar(m_pv_eel, "meshy");
        var_pv_pixelsx  = NSEEL_VM_regvar(m_pv_eel, "pixelsx");
        var_pv_pixelsy  = NSEEL_VM_regvar(m_pv_eel, "pixelsy");
        var_pv_aspectx  = NSEEL_VM_regvar(m_pv_eel, "aspectx");
        var_pv_aspecty  = NSEEL_VM_regvar(m_pv_eel, "aspecty");
    }

    if (flags & RECOMPILE_WAVE_CODE)
    {
        for (int i=0; i<MAX_CUSTOM_WAVES; i++)
        {
	        NSEEL_VM_resetvars(m_wave[i].m_pf_eel);
	        m_wave[i].var_pf_time		= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "time");		// i
	        m_wave[i].var_pf_fps 		= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "fps");		// i
	        m_wave[i].var_pf_frame      = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "frame");     // i
	        m_wave[i].var_pf_progress   = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "progress");  // i
            for (int vi=0; vi<NUM_Q_VAR; vi++)
            {
                char buf[16];
                sprintf(buf, "q%d", vi+1);
                m_wave[i].var_pf_q[vi] = NSEEL_VM_regvar(m_wave[i].m_pf_eel, buf);
            }
            for (int wi = 0; wi < NUM_W_VAR; ++wi)
            {
                char buf[16];
                sprintf(buf, "w%d", wi + 1);
                m_wave[i].var_pf_w[wi] = NSEEL_VM_regvar(m_wave[i].m_pf_eel, buf);
            }
            for (vi=0; vi<NUM_T_VAR; vi++)
            {
                char buf[16];
                sprintf(buf, "t%d", vi+1);
                m_wave[i].var_pf_t[vi] = NSEEL_VM_regvar(m_wave[i].m_pf_eel, buf);
            }
	        m_wave[i].var_pf_bass		= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "bass");		// i
	        m_wave[i].var_pf_mid		= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "mid");		// i
	        m_wave[i].var_pf_treb		= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "treb");		// i
	        m_wave[i].var_pf_bass_att	= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "bass_att");	// i
	        m_wave[i].var_pf_mid_att	= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "mid_att");	// i
	        m_wave[i].var_pf_treb_att	= NSEEL_VM_regvar(m_wave[i].m_pf_eel, "treb_att");	// i
	        m_wave[i].var_pf_r          = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "r");         // i/o
	        m_wave[i].var_pf_g          = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "g");         // i/o
	        m_wave[i].var_pf_b          = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "b");         // i/o
	        m_wave[i].var_pf_a          = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "a");         // i/o
            m_wave[i].var_pf_samples    = NSEEL_VM_regvar(m_wave[i].m_pf_eel, "samples");   // i/o

	        NSEEL_VM_resetvars(m_wave[i].m_pp_eel);
	        m_wave[i].var_pp_time		= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "time");		// i
	        m_wave[i].var_pp_fps 		= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "fps");		// i
	        m_wave[i].var_pp_frame      = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "frame");     // i
	        m_wave[i].var_pp_progress   = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "progress");  // i
            for (vi=0; vi<NUM_Q_VAR; vi++)
            {
                char buf[16];
                sprintf(buf, "q%d", vi+1);
                m_wave[i].var_pp_q[vi] = NSEEL_VM_regvar(m_wave[i].m_pp_eel, buf);
            }
            for (int wi = 0; wi < NUM_W_VAR; ++wi)
            {
                char buf[16];
                sprintf(buf, "w%d", wi + 1);
                m_wave[i].var_pp_w[wi] = NSEEL_VM_regvar(m_wave[i].m_pp_eel, buf);
            }
            for (vi=0; vi<NUM_T_VAR; vi++)
            {
                char buf[16];
                sprintf(buf, "t%d", vi+1);
                m_wave[i].var_pp_t[vi] = NSEEL_VM_regvar(m_wave[i].m_pp_eel, buf);
            }
	        m_wave[i].var_pp_bass		= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "bass");		// i
	        m_wave[i].var_pp_mid		= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "mid");		// i
	        m_wave[i].var_pp_treb		= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "treb");		// i
	        m_wave[i].var_pp_bass_att	= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "bass_att");	// i
	        m_wave[i].var_pp_mid_att	= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "mid_att");	// i
	        m_wave[i].var_pp_treb_att	= NSEEL_VM_regvar(m_wave[i].m_pp_eel, "treb_att");	// i
            m_wave[i].var_pp_sample     = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "sample");    // i
            m_wave[i].var_pp_value1     = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "value1");    // i
            m_wave[i].var_pp_value2     = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "value2");    // i
	        m_wave[i].var_pp_x          = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "x");         // i/o
	        m_wave[i].var_pp_y          = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "y");         // i/o
	        m_wave[i].var_pp_r          = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "r");         // i/o
	        m_wave[i].var_pp_g          = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "g");         // i/o
	        m_wave[i].var_pp_b          = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "b");         // i/o
	        m_wave[i].var_pp_a          = NSEEL_VM_regvar(m_wave[i].m_pp_eel, "a");         // i/o
        }
    }

    if (flags & RECOMPILE_SHAPE_CODE)
    {
        for (int i=0; i<MAX_CUSTOM_SHAPES; i++)
        {
	        NSEEL_VM_resetvars(m_shape[i].m_pf_eel);
	        m_shape[i].var_pf_time		= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "time");		// i
	        m_shape[i].var_pf_fps 		= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "fps");		// i
	        m_shape[i].var_pf_frame      = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "frame");     // i
	        m_shape[i].var_pf_progress   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "progress");  // i
            for (int vi=0; vi<NUM_Q_VAR; vi++)
            {
                char buf[16];
                sprintf(buf, "q%d", vi+1);
                m_shape[i].var_pf_q[vi] = NSEEL_VM_regvar(m_shape[i].m_pf_eel, buf);
            }
            for (int wi = 0; wi < NUM_W_VAR; ++wi)
            {
                char buf[16];
                sprintf(buf, "w%d", wi + 1);
                m_shape[i].var_pf_w[wi] = NSEEL_VM_regvar(m_shape[i].m_pf_eel, buf);
            }
            for (vi=0; vi<NUM_T_VAR; vi++)
            {
                char buf[16];
                sprintf(buf, "t%d", vi+1);
                m_shape[i].var_pf_t[vi] = NSEEL_VM_regvar(m_shape[i].m_pf_eel, buf);
            }
	        m_shape[i].var_pf_bass		= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "bass");		// i
	        m_shape[i].var_pf_mid		= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "mid");		// i
	        m_shape[i].var_pf_treb		= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "treb");		// i
	        m_shape[i].var_pf_bass_att	= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "bass_att");	// i
	        m_shape[i].var_pf_mid_att	= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "mid_att");	// i
	        m_shape[i].var_pf_treb_att	= NSEEL_VM_regvar(m_shape[i].m_pf_eel, "treb_att");	// i
	        m_shape[i].var_pf_x          = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "x");         // i/o
	        m_shape[i].var_pf_y          = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "y");         // i/o
	        m_shape[i].var_pf_rad        = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "rad");         // i/o
	        m_shape[i].var_pf_ang        = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "ang");         // i/o
	        m_shape[i].var_pf_tex_ang    = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "tex_ang");         // i/o
	        m_shape[i].var_pf_tex_zoom   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "tex_zoom");         // i/o
	        m_shape[i].var_pf_tex_capture = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "tex_capture");      // i/o
	        m_shape[i].var_pf_tex_cx     = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "tex_cx");           // i/o
	        m_shape[i].var_pf_tex_cy     = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "tex_cy");           // i/o
	        m_shape[i].var_pf_sides      = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "sides");         // i/o
	        m_shape[i].var_pf_textured   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "textured");         // i/o
            m_shape[i].var_pf_x_wrap_mode = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "x_wrap_mode");
            m_shape[i].var_pf_y_wrap_mode = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "y_wrap_mode");
	        m_shape[i].var_pf_instance   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "instance");         // i/o
	        m_shape[i].var_pf_instances  = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "num_inst");         // i/o
	        m_shape[i].var_pf_additive   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "additive");         // i/o
	        m_shape[i].var_pf_thick      = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "thick");         // i/o
	        m_shape[i].var_pf_r          = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "r");         // i/o
	        m_shape[i].var_pf_g          = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "g");         // i/o
	        m_shape[i].var_pf_b          = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "b");         // i/o
	        m_shape[i].var_pf_a          = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "a");         // i/o
	        m_shape[i].var_pf_r2         = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "r2");         // i/o
	        m_shape[i].var_pf_g2         = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "g2");         // i/o
	        m_shape[i].var_pf_b2         = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "b2");         // i/o
	        m_shape[i].var_pf_a2         = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "a2");         // i/o
	        m_shape[i].var_pf_border_r   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "border_r");         // i/o
	        m_shape[i].var_pf_border_g   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "border_g");         // i/o
	        m_shape[i].var_pf_border_b   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "border_b");         // i/o
	        m_shape[i].var_pf_border_a   = NSEEL_VM_regvar(m_shape[i].m_pf_eel, "border_a");         // i/o
        }
    }
}
void CState::Default(DWORD ApplyFlags)
{
	// DON'T FORGET TO ADD NEW VARIABLES TO BLEND FUNCTION, IMPORT, and EXPORT AS WELL!!!!!!!!

    if ( (ApplyFlags & STATE_GENERAL) &&    // check for these 3 @ same time,
         (ApplyFlags & STATE_MOTION) &&     // so a preset switch w/ warp/comp lock
         (ApplyFlags & STATE_WAVE)        // updates the name, but mash-ups don't.
        )
    {
        lstrcpyW(m_szDesc, INVALID_PRESET_DESC);
	    //lstrcpy(m_szSection, "n/a");

        m_fPresetStartTime = -1;
    }

    m_nMinPSVersion   = 0;
    m_nMaxPSVersion   = 0;

    m_bBlending				= false;

    // general:
    if (ApplyFlags & STATE_GENERAL)
    {
        m_fRating				= 3.0f;
	    m_fDecay				= 0.98f;	// 1.0 = none, 0.95 = heavy decay
		m_fDecayR               = 0.0f;     // Zero inherits scalar decay.
		m_fDecayG               = 0.0f;     // Zero inherits scalar decay.
		m_fDecayB               = 0.0f;     // Zero inherits scalar decay.
		m_fFFTAttack			= 0.5f;
		m_fFFTDecay				= 0.7f;
	    m_fGammaAdj				= 2.0f;		// 1.0 = reg; +2.0 = double, +3.0 = triple...
	    m_fVideoEchoZoom		= 2.0f;
	    m_fVideoEchoAlpha		= 0.0f;
	    m_nVideoEchoOrientation	= 0;		// 0-3
        m_nEchoWrapX = m_nEchoWrapY = -1;
	    m_bRedBlueStereo		= false;
	    m_bBrighten				= false;
	    m_bDarken				= false;
	    m_bTexWrap				= true;
        m_nWrapModeX = m_nWrapModeY = -1;
	    m_bDarkenCenter			= false;
	    m_bSolarize				= false;
	    m_bInvert				= false;
	    m_fShader				= 0.0f;
	    m_fBlur1Min             = 0.0f;
	    m_fBlur2Min             = 0.0f;
	    m_fBlur3Min             = 0.0f;
	    m_fBlur1Max             = 1.0f;
	    m_fBlur2Max             = 1.0f;
	    m_fBlur3Max             = 1.0f;
	    m_fBlur1EdgeDarken      = 0.25f;
    }


    // wave:
    if (ApplyFlags & STATE_WAVE)
    {
	    m_nWaveMode				= 0;
	     m_nOldWaveMode			= -1;
	    m_bAdditiveWaves		= false;
	    m_bWaveDots				= false;
	    m_bWaveThick            = false;
        m_fWaveAlpha			= 0.8f;
	    m_fWaveScale			= 1.0f;
	    m_fWaveSmoothing		= 0.75f;	// 0 = no smoothing, 0.9 = HEAVY smoothing
	    m_fWaveParam			= 0.0f;
	    m_bModWaveAlphaByVolume = false;
	    m_fModWaveAlphaStart	= 0.75f;		// when relative volume hits this level, alpha -> 0
	    m_fModWaveAlphaEnd		= 0.95f;		// when relative volume hits this level, alpha -> 1
	    m_fWaveR		= 1.0f;
	    m_fWaveG		= 1.0f;
	    m_fWaveB		= 1.0f;
	    m_fWaveX		= 0.5f;
	    m_fWaveY		= 0.5f;
	    m_bMaximizeWaveColor	= true;
	    m_fMvX				  	= 12.0f;
	    m_fMvY					= 9.0f;
	    m_fMvDX                 = 0.0f;
	    m_fMvDY                 = 0.0f;
	    m_fMvL				  	= 0.9f;
	    m_fMvR                  = 1.0f;
	    m_fMvG                  = 1.0f;
	    m_fMvB                  = 1.0f;
	    m_fMvA                  = 1.0f;

        for (double& value : w_values_from_wave)
            value = 0;

        for (int i=0; i<MAX_CUSTOM_WAVES; i++)
        {
            m_wave[i].enabled = 0;
            m_wave[i].samples = 512;
            m_wave[i].sep = 0;
            m_wave[i].scaling = 1.0f;
            m_wave[i].smoothing = 0.5f;
            m_wave[i].r = 1.0f;
            m_wave[i].g = 1.0f;
            m_wave[i].b = 1.0f;
            m_wave[i].a = 1.0f;
            m_wave[i].bSpectrum = 0;
            m_wave[i].bUseDots = 0;
            m_wave[i].bDrawThick = 0;
            m_wave[i].bDrawBack = 0;
            m_wave[i].bAdditive = 0;
        }
        for (i=0; i<MAX_CUSTOM_SHAPES; i++)
        {
            m_shape[i].enabled = 0;
            m_shape[i].sides   = 4;
            m_shape[i].additive = 0;
            m_shape[i].thickOutline = 0;
            m_shape[i].x_wrap_mode = m_shape[i].y_wrap_mode = -1;
            m_shape[i].bDrawBack = 0;
            m_shape[i].textured = 0;
            m_shape[i].instances = 1;
            m_shape[i].tex_zoom = 1.0f;
            m_shape[i].tex_ang  = 0.0f;
            m_shape[i].tex_capture = 1;
            m_shape[i].tex_cx   = 0.5f;
            m_shape[i].tex_cy   = 0.5f;
            m_shape[i].x = 0.5f;
            m_shape[i].y = 0.5f;
            m_shape[i].rad = 0.1f;
            m_shape[i].ang = 0.0f;
            m_shape[i].r = 1.0f;
            m_shape[i].g = 0.0f;
            m_shape[i].b = 0.0f;
            m_shape[i].a = 1.0f;
            m_shape[i].r2 = 0.0f;
            m_shape[i].g2 = 1.0f;
            m_shape[i].b2 = 0.0f;
            m_shape[i].a2 = 0.0f;
            m_shape[i].border_r = 1.0f;
            m_shape[i].border_g = 1.0f;
            m_shape[i].border_b = 1.0f;
            m_shape[i].border_a = 0.1f;
        }
        for (i=0; i<MAX_CUSTOM_WAVES; i++)
        {
            m_wave[i].m_szInit[0] = 0;
            m_wave[i].m_szPerFrame[0] = 0;
            m_wave[i].m_szPerPoint[0] = 0;
        }
        for (i=0; i<MAX_CUSTOM_SHAPES; i++)
        {
            m_shape[i].m_szInit[0] = 0;
            m_shape[i].m_szPerFrame[0] = 0;
            //m_shape[i].m_szPerPoint[0] = 0;
        }
    }

    // motion:
    if (ApplyFlags & STATE_MOTION)
    {
        m_fWarpAnimSpeed		= 1.0f;		// additional timescaling for warp animation
	    m_fWarpScale			= 1.0f;
	    m_fZoomExponent			= 1.0f;
	    m_fZoom			= 1.0f;
	    m_fRot 			= 0.0f;
	    m_fRotCX		= 0.5f;
	    m_fRotCY		= 0.5f;
	    m_fXPush		= 0.0f;
	    m_fYPush		= 0.0f;
	    m_fWarpAmount	= 1.0f;
	    m_fStretchX     = 1.0f;
	    m_fStretchY     = 1.0f;
	    m_fOuterBorderSize = 0.01f;
	    m_fOuterBorderR	= 0.0f;
	    m_fOuterBorderG	= 0.0f;
	    m_fOuterBorderB	= 0.0f;
	    m_fOuterBorderA	= 0.0f;
	    m_fInnerBorderSize = 0.01f;
	    m_fInnerBorderR	= 0.25f;
	    m_fInnerBorderG	= 0.25f;
	    m_fInnerBorderB	= 0.25f;
	    m_fInnerBorderA	= 0.0f;

        // clear all code strings:
        m_szPerFrameInit[0] = 0;
        m_szPerFrameExpr[0] = 0;
        m_szPerPixelExpr[0] = 0;
    }

	// DON'T FORGET TO ADD NEW VARIABLES TO BLEND FUNCTION, IMPORT, and EXPORT AS WELL!!!!!!!!
	// ALSO BE SURE TO REGISTER THEM ON THE MAIN MENU (SEE MILKDROP.CPP)

    // warp shader
    if (ApplyFlags & STATE_WARP)
    {
        m_szWarpShadersText[0] = 0;
        m_nWarpPSVersion   = 0;
    }

    // comp shader
    if (ApplyFlags & STATE_COMP)
    {
        m_szCompShadersText[0] = 0;
        m_nCompPSVersion   = 0;
    }

    RandomizePresetVars();

	FreeVarsAndCode();
}

void CState::StartBlendFrom(CState *s_from, float fAnimTime, float fTimespan)
{
	CState *s_to = this;

	// bools, ints, and strings instantly change

	s_to->m_fVideoEchoAlphaOld		 = s_from->m_fVideoEchoAlpha.eval(-1);
	s_to->m_nVideoEchoOrientationOld = s_from->m_nVideoEchoOrientation;
	s_to->m_nOldWaveMode			 = s_from->m_nWaveMode;

	/*
	s_to->m_fVideoEchoAlphaOld		 = s_from->m_fVideoEchoAlpha.eval(-1);
	s_to->m_nVideoEchoOrientationOld = s_from->m_nVideoEchoOrientation;

	s_to->m_nOldWaveMode			= s_from->m_nWaveMode;
	s_to->m_nWaveMode				= s_from->m_nWaveMode;
	s_to->m_bAdditiveWaves			= s_from->m_bAdditiveWaves;
	s_to->m_nVideoEchoOrientation	= s_from->m_nVideoEchoOrientation;
	s_to->m_fWarpAnimSpeed			= s_from->m_fWarpAnimSpeed;	// would req. 10 phase-matches to blend this one!!!
	s_to->m_bWaveDots				= s_from->m_bWaveDots;
	s_to->m_bWaveThick				= s_from->m_bWaveThick;
	s_to->m_bModWaveAlphaByVolume	= s_from->m_bModWaveAlphaByVolume;
	s_to->m_bMaximizeWaveColor		= s_from->m_bMaximizeWaveColor;
	s_to->m_bTexWrap				= s_from->m_bTexWrap;
	s_to->m_bDarkenCenter			= s_from->m_bDarkenCenter;
	s_to->m_bRedBlueStereo			= s_from->m_bRedBlueStereo;
	s_to->m_bBrighten				= s_from->m_bBrighten;
	s_to->m_bDarken					= s_from->m_bDarken;
	s_to->m_bSolarize				= s_from->m_bSolarize;
	s_to->m_bInvert					= s_from->m_bInvert;
	s_to->m_fRating					= s_from->m_fRating;
	*/

	// expr. eval. also copies over immediately (replaces prev.)
	m_bBlending = true;
	m_fBlendStartTime = fAnimTime;
	m_fBlendDuration = fTimespan;

	/*
	//for (int e=0; e<MAX_EVALS; e++)
	{
		char szTemp[MAX_BIGSTRING_LEN];

		lstrcpy(szTemp, m_szPerFrameExpr);
		lstrcpy(m_szPerFrameExpr, s_to->m_szPerFrameExpr);
		lstrcpy(s_to->m_szPerFrameExpr, szTemp);

		lstrcpy(szTemp, m_szPerPixelExpr);
		lstrcpy(m_szPerPixelExpr, s_to->m_szPerPixelExpr);
		lstrcpy(s_to->m_szPerPixelExpr, szTemp);

		lstrcpy(szTemp, m_szPerFrameInit);
		lstrcpy(m_szPerFrameInit, s_to->m_szPerFrameInit);
		lstrcpy(s_to->m_szPerFrameInit, szTemp);
	}
	RecompileExpressions();
	s_to->RecompileExpressions();

	lstrcpy(m_szDesc,    s_to->m_szDesc);
	//lstrcpy(m_szSection, s_to->m_szSection);
	*/

	// CBlendableFloats & SuperValues blend over time
	m_fGammaAdj      .StartBlendFrom(&s_from->m_fGammaAdj      , fAnimTime, fTimespan);
	m_fVideoEchoZoom .StartBlendFrom(&s_from->m_fVideoEchoZoom , fAnimTime, fTimespan);
	m_fVideoEchoAlpha.StartBlendFrom(&s_from->m_fVideoEchoAlpha, fAnimTime, fTimespan);
	m_fDecay         .StartBlendFrom(&s_from->m_fDecay         , fAnimTime, fTimespan);
	m_fFFTAttack     .StartBlendFrom(&s_from->m_fFFTAttack     , fAnimTime, fTimespan);
	m_fFFTDecay      .StartBlendFrom(&s_from->m_fFFTDecay      , fAnimTime, fTimespan);
	m_fWaveAlpha     .StartBlendFrom(&s_from->m_fWaveAlpha     , fAnimTime, fTimespan);
	m_fWaveScale     .StartBlendFrom(&s_from->m_fWaveScale     , fAnimTime, fTimespan);
	m_fWaveSmoothing .StartBlendFrom(&s_from->m_fWaveSmoothing , fAnimTime, fTimespan);
	m_fWaveParam     .StartBlendFrom(&s_from->m_fWaveParam     , fAnimTime, fTimespan);
	m_fWarpScale     .StartBlendFrom(&s_from->m_fWarpScale     , fAnimTime, fTimespan);
	m_fZoomExponent  .StartBlendFrom(&s_from->m_fZoomExponent  , fAnimTime, fTimespan);
	m_fShader        .StartBlendFrom(&s_from->m_fShader        , fAnimTime, fTimespan);
	m_fModWaveAlphaStart.StartBlendFrom(&s_from->m_fModWaveAlphaStart, fAnimTime, fTimespan);
	m_fModWaveAlphaEnd  .StartBlendFrom(&s_from->m_fModWaveAlphaEnd, fAnimTime, fTimespan);

	m_fZoom		.StartBlendFrom(&s_from->m_fZoom		, fAnimTime, fTimespan);
	m_fRot 		.StartBlendFrom(&s_from->m_fRot 		, fAnimTime, fTimespan);
	m_fRotCX	.StartBlendFrom(&s_from->m_fRotCX		, fAnimTime, fTimespan);
	m_fRotCY	.StartBlendFrom(&s_from->m_fRotCY		, fAnimTime, fTimespan);
	m_fXPush	.StartBlendFrom(&s_from->m_fXPush		, fAnimTime, fTimespan);
	m_fYPush	.StartBlendFrom(&s_from->m_fYPush		, fAnimTime, fTimespan);
	m_fWarpAmount.StartBlendFrom(&s_from->m_fWarpAmount,fAnimTime, fTimespan);
	m_fStretchX .StartBlendFrom(&s_from->m_fStretchX	, fAnimTime, fTimespan);
	m_fStretchY .StartBlendFrom(&s_from->m_fStretchY	, fAnimTime, fTimespan);
	m_fWaveR	.StartBlendFrom(&s_from->m_fWaveR		, fAnimTime, fTimespan);
	m_fWaveG	.StartBlendFrom(&s_from->m_fWaveG		, fAnimTime, fTimespan);
	m_fWaveB	.StartBlendFrom(&s_from->m_fWaveB		, fAnimTime, fTimespan);
	m_fWaveX	.StartBlendFrom(&s_from->m_fWaveX		, fAnimTime, fTimespan);
	m_fWaveY	.StartBlendFrom(&s_from->m_fWaveY		, fAnimTime, fTimespan);
	m_fOuterBorderSize	.StartBlendFrom(&s_from->m_fOuterBorderSize	, fAnimTime, fTimespan);
	m_fOuterBorderR		.StartBlendFrom(&s_from->m_fOuterBorderR	, fAnimTime, fTimespan);
	m_fOuterBorderG		.StartBlendFrom(&s_from->m_fOuterBorderG	, fAnimTime, fTimespan);
	m_fOuterBorderB		.StartBlendFrom(&s_from->m_fOuterBorderB	, fAnimTime, fTimespan);
	m_fOuterBorderA		.StartBlendFrom(&s_from->m_fOuterBorderA	, fAnimTime, fTimespan);
	m_fInnerBorderSize	.StartBlendFrom(&s_from->m_fInnerBorderSize	, fAnimTime, fTimespan);
	m_fInnerBorderR		.StartBlendFrom(&s_from->m_fInnerBorderR	, fAnimTime, fTimespan);
	m_fInnerBorderG		.StartBlendFrom(&s_from->m_fInnerBorderG	, fAnimTime, fTimespan);
	m_fInnerBorderB		.StartBlendFrom(&s_from->m_fInnerBorderB	, fAnimTime, fTimespan);
	m_fInnerBorderA		.StartBlendFrom(&s_from->m_fInnerBorderA	, fAnimTime, fTimespan);
	m_fMvX				.StartBlendFrom(&s_from->m_fMvX				, fAnimTime, fTimespan);
	m_fMvY				.StartBlendFrom(&s_from->m_fMvY				, fAnimTime, fTimespan);
	m_fMvDX				.StartBlendFrom(&s_from->m_fMvDX			, fAnimTime, fTimespan);
	m_fMvDY				.StartBlendFrom(&s_from->m_fMvDY			, fAnimTime, fTimespan);
	m_fMvL				.StartBlendFrom(&s_from->m_fMvL				, fAnimTime, fTimespan);
	m_fMvR				.StartBlendFrom(&s_from->m_fMvR				, fAnimTime, fTimespan);
	m_fMvG				.StartBlendFrom(&s_from->m_fMvG				, fAnimTime, fTimespan);
	m_fMvB				.StartBlendFrom(&s_from->m_fMvB				, fAnimTime, fTimespan);
	m_fMvA				.StartBlendFrom(&s_from->m_fMvA				, fAnimTime, fTimespan);
    m_fBlur1Min         .StartBlendFrom(&s_from->m_fBlur1Min        , fAnimTime, fTimespan);
    m_fBlur2Min         .StartBlendFrom(&s_from->m_fBlur2Min        , fAnimTime, fTimespan);
    m_fBlur3Min         .StartBlendFrom(&s_from->m_fBlur3Min        , fAnimTime, fTimespan);
    m_fBlur1Max         .StartBlendFrom(&s_from->m_fBlur1Max        , fAnimTime, fTimespan);
    m_fBlur2Max         .StartBlendFrom(&s_from->m_fBlur2Max        , fAnimTime, fTimespan);
    m_fBlur3Max         .StartBlendFrom(&s_from->m_fBlur3Max        , fAnimTime, fTimespan);
    m_fBlur1EdgeDarken  .StartBlendFrom(&s_from->m_fBlur1EdgeDarken , fAnimTime, fTimespan);

	// if motion vectors were transparent before, don't morph the # in X and Y - just
	// start in the right place, and fade them in.
	bool bOldStateTransparent = (s_from->m_fMvA.eval(-1) < 0.001f);
	bool bNewStateTransparent = (s_to->m_fMvA.eval(-1) < 0.001f);
	if (!bOldStateTransparent && bNewStateTransparent)
	{
		s_from->m_fMvX = s_to->m_fMvX.eval(fAnimTime);
		s_from->m_fMvY = s_to->m_fMvY.eval(fAnimTime);
		s_from->m_fMvDX = s_to->m_fMvDX.eval(fAnimTime);
		s_from->m_fMvDY = s_to->m_fMvDY.eval(fAnimTime);
		s_from->m_fMvL = s_to->m_fMvL.eval(fAnimTime);
		s_from->m_fMvR = s_to->m_fMvR.eval(fAnimTime);
		s_from->m_fMvG = s_to->m_fMvG.eval(fAnimTime);
		s_from->m_fMvB = s_to->m_fMvB.eval(fAnimTime);
	}
	if (bNewStateTransparent && !bOldStateTransparent)
	{
		s_to->m_fMvX = s_from->m_fMvX.eval(fAnimTime);
		s_to->m_fMvY = s_from->m_fMvY.eval(fAnimTime);
		s_to->m_fMvDX = s_from->m_fMvDX.eval(fAnimTime);
		s_to->m_fMvDY = s_from->m_fMvDY.eval(fAnimTime);
		s_to->m_fMvL = s_from->m_fMvL.eval(fAnimTime);
		s_to->m_fMvR = s_from->m_fMvR.eval(fAnimTime);
		s_to->m_fMvG = s_from->m_fMvG.eval(fAnimTime);
		s_to->m_fMvB = s_from->m_fMvB.eval(fAnimTime);
	}

}

void WriteCode(FILE* fOut, int i, char* pStr, char* prefix, bool bPrependApostrophe = false)
{
	char szLineName[32];
	int line = 1;
	int start_pos = 0;
	int char_pos = 0;

	while (pStr[start_pos] != 0)
	{
		while (	pStr[char_pos] != 0 &&
				pStr[char_pos] != LINEFEED_CONTROL_CHAR)
			char_pos++;

		sprintf(szLineName, "%s%d", prefix, line);

		char ch = pStr[char_pos];
		pStr[char_pos] = 0;
		//if (!WritePrivateProfileString(szSectionName,szLineName,&pStr[start_pos],szIniFile)) return false;
        fprintf(fOut, "%s=%s%s\n", szLineName, bPrependApostrophe ? "`" : "", &pStr[start_pos]);
		pStr[char_pos] = ch;

		if (pStr[char_pos] != 0) char_pos++;
		start_pos = char_pos;
		line++;
	}
}

bool CState::Export(const wchar_t *szIniFile)
{
	FILE *fOut = _wfopen(szIniFile, L"w");
	if (!fOut) return false;

	SYSTEMTIME st;
	GetLocalTime(&st);

	fprintf(fOut, "This preset has been created/edited using BeatDrop Music Visualizer v1.6 on %02d/%02d/%02d at %02d:%02d:%02d.\n", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute, st.wSecond);
	fprintf(fOut, "Try creating your own preset by getting this from https://officialincubo.github.io/BeatDrop-Music-Visualizer\n");
	fprintf(fOut, "Please refer the preset authoring guide on BeatDrop Resources/docs folder before creating your own.\n");
	fprintf(fOut, "Follow @BeatDropVis on Twitter/X for news! Also join and chat with us on Discord: https://discord.gg/rp5cBDtGuM\n");
	fprintf(fOut, "###################################################################################################\n\n");

    // IMPORTANT: THESE MUST BE THE FIRST TWO LINES.  Otherwise it is assumed to be a MilkDrop 1-era preset.
    if (m_nMaxPSVersion > 0)
    {
        fprintf(fOut, "MILKDROP_PRESET_VERSION=%d\n", CUR_MILKDROP_PRESET_VERSION);
        fprintf(fOut, "PSVERSION=%d\n"     ,m_nMaxPSVersion);  // the max
        fprintf(fOut, "PSVERSION_WARP=%d\n",m_nWarpPSVersion);
        fprintf(fOut, "PSVERSION_COMP=%d\n",m_nCompPSVersion);
    }

    // just for backwards compatibility; MilkDrop 1 can read MilkDrop 2 presets, minus the new features.
    // (...this section name allows the GetPrivateProfile*() functions to still work on milkdrop 1)
	fprintf(fOut, "[preset00]\n");

	fprintf(fOut, "%s=%.3f\n", "fRating",                m_fRating);
	fprintf(fOut, "%s=%.3f\n", "fGammaAdj",              m_fGammaAdj.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fDecay",                 m_fDecay.eval(-1));
	fprintf(fOut, "%s=%.5f\n", "fDecayR",                m_fDecayR.eval(-1));
	fprintf(fOut, "%s=%.5f\n", "fDecayG",                m_fDecayG.eval(-1));
	fprintf(fOut, "%s=%.5f\n", "fDecayB",                m_fDecayB.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "FFTAttack",				 m_fFFTAttack.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "FFTDecay",				 m_fFFTDecay.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fVideoEchoZoom",         m_fVideoEchoZoom.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fVideoEchoAlpha",        m_fVideoEchoAlpha.eval(-1));

	fprintf(fOut, "%s=%d\n", "nVideoEchoOrientation",  m_nVideoEchoOrientation);
    if (m_nEchoWrapX >= 0)
        fprintf(fOut, "nEchoWrap_x=%d\n", m_nEchoWrapX);
    if (m_nEchoWrapY >= 0)
        fprintf(fOut, "nEchoWrap_y=%d\n", m_nEchoWrapY);
	fprintf(fOut, "%s=%d\n", "nWaveMode",              m_nWaveMode);
	fprintf(fOut, "%s=%d\n", "bAdditiveWaves",         m_bAdditiveWaves);
	fprintf(fOut, "%s=%d\n", "bWaveDots",              m_bWaveDots);
	fprintf(fOut, "%s=%d\n", "bWaveThick",             m_bWaveThick);
	fprintf(fOut, "%s=%d\n", "bModWaveAlphaByVolume",  m_bModWaveAlphaByVolume);
	fprintf(fOut, "%s=%d\n", "bMaximizeWaveColor",     m_bMaximizeWaveColor);
	fprintf(fOut, "%s=%d\n", "bTexWrap",               m_bTexWrap			);
    // Missing axes continue to follow bTexWrap when reloaded.
    if (m_nWrapModeX >= 0)
        fprintf(fOut, "nWrapMode_x=%d\n", m_nWrapModeX);
    if (m_nWrapModeY >= 0)
        fprintf(fOut, "nWrapMode_y=%d\n", m_nWrapModeY);
	fprintf(fOut, "%s=%d\n", "bDarkenCenter",          m_bDarkenCenter		);
	fprintf(fOut, "%s=%d\n", "bRedBlueStereo",         m_bRedBlueStereo     );
	fprintf(fOut, "%s=%d\n", "bBrighten",              m_bBrighten			);
	fprintf(fOut, "%s=%d\n", "bDarken",                m_bDarken			);
	fprintf(fOut, "%s=%d\n", "bSolarize",              m_bSolarize			);
	fprintf(fOut, "%s=%d\n", "bInvert",                m_bInvert			);

	fprintf(fOut, "%s=%.3f\n", "fWaveAlpha",             m_fWaveAlpha.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fWaveScale",             m_fWaveScale.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fWaveSmoothing",         m_fWaveSmoothing.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fWaveParam",             m_fWaveParam.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fModWaveAlphaStart",     m_fModWaveAlphaStart.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fModWaveAlphaEnd",       m_fModWaveAlphaEnd.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fWarpAnimSpeed",         m_fWarpAnimSpeed);
	fprintf(fOut, "%s=%.3f\n", "fWarpScale",             m_fWarpScale.eval(-1));
	fprintf(fOut, "%s=%.5f\n", "fZoomExponent",          m_fZoomExponent.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "fShader",                m_fShader.eval(-1));

	fprintf(fOut, "%s=%.5f\n", "zoom",                   m_fZoom      .eval(-1));
	fprintf(fOut, "%s=%.5f\n", "rot",                    m_fRot       .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "cx",                     m_fRotCX     .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "cy",                     m_fRotCY     .eval(-1));
	fprintf(fOut, "%s=%.5f\n", "dx",                     m_fXPush     .eval(-1));
	fprintf(fOut, "%s=%.5f\n", "dy",                     m_fYPush     .eval(-1));
	fprintf(fOut, "%s=%.5f\n", "warp",                   m_fWarpAmount.eval(-1));
	fprintf(fOut, "%s=%.5f\n", "sx",                     m_fStretchX  .eval(-1));
	fprintf(fOut, "%s=%.5f\n", "sy",                     m_fStretchY  .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "wave_r",                 m_fWaveR     .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "wave_g",                 m_fWaveG     .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "wave_b",                 m_fWaveB     .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "wave_x",                 m_fWaveX     .eval(-1));
	fprintf(fOut, "%s=%.3f\n", "wave_y",                 m_fWaveY     .eval(-1));

	fprintf(fOut, "%s=%.3f\n", "ob_size",             m_fOuterBorderSize.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ob_r",                m_fOuterBorderR.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ob_g",                m_fOuterBorderG.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ob_b",                m_fOuterBorderB.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ob_a",                m_fOuterBorderA.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ib_size",             m_fInnerBorderSize.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ib_r",                m_fInnerBorderR.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ib_g",                m_fInnerBorderG.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ib_b",                m_fInnerBorderB.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "ib_a",                m_fInnerBorderA.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "nMotionVectorsX",     m_fMvX.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "nMotionVectorsY",     m_fMvY.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_dx",               m_fMvDX.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_dy",               m_fMvDY.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_l",                m_fMvL.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_r",                m_fMvR.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_g",                m_fMvG.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_b",                m_fMvB.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "mv_a",                m_fMvA.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b1n",                 m_fBlur1Min.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b2n",                 m_fBlur2Min.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b3n",                 m_fBlur3Min.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b1x",                 m_fBlur1Max.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b2x",                 m_fBlur2Max.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b3x",                 m_fBlur3Max.eval(-1));
	fprintf(fOut, "%s=%.3f\n", "b1ed",                m_fBlur1EdgeDarken.eval(-1));

    for (int i=0; i<MAX_CUSTOM_WAVES; i++)
	    if (m_wave[i].enabled) //Only saves the enabled custom waves
        	m_wave[i].Export(fOut, L"dummy_filename", i);

    for (i=0; i<MAX_CUSTOM_SHAPES; i++)
	    if (m_shape[i].enabled) //Only saves the enabled custom shapes
        	m_shape[i].Export(fOut, L"dummy_filename", i);

	// write out arbitrary expressions, one line at a time
    WriteCode(fOut, i, m_szPerFrameInit, "per_frame_init_");
    WriteCode(fOut, i, m_szPerFrameExpr, "per_frame_");
    WriteCode(fOut, i, m_szPerPixelExpr, "per_pixel_");
    if (m_nWarpPSVersion >= MD2_PS_2_0)
        WriteCode(fOut, i, m_szWarpShadersText, "warp_", true);
    if (m_nCompPSVersion >= MD2_PS_2_0)
        WriteCode(fOut, i, m_szCompShadersText, "comp_", true);

	fclose(fOut);

	return true;
}

int  CWave::Export(FILE* fOut, const wchar_t *szFile, int i)
{
    FILE* f2 = fOut;
    if (!fOut)
    {
	    f2 = _wfopen(szFile, L"w");
        if (!f2) return 0;
    }

	fprintf(f2, "wavecode_%d_%s=%d\n", i, "enabled",    enabled);
	fprintf(f2, "wavecode_%d_%s=%d\n", i, "samples",    samples);
	fprintf(f2, "wavecode_%d_%s=%d\n", i, "sep",        sep    );
	fprintf(f2, "wavecode_%d_%s=%d\n", i, "bSpectrum",  bSpectrum);
	fprintf(f2, "wavecode_%d_%s=%d\n", i, "bUseDots",   bUseDots);
	fprintf(f2, "wavecode_%d_%s=%d\n", i, "bDrawThick", bDrawThick);
	fprintf(f2, "wavecode_%d_bDrawBack=%d\n", i, bDrawBack);
	fprintf(f2, "wavecode_%d_%s=%d\n", i, "bAdditive",  bAdditive);
	fprintf(f2, "wavecode_%d_%s=%.5f\n", i, "scaling",    scaling);
	fprintf(f2, "wavecode_%d_%s=%.5f\n", i, "smoothing",  smoothing);
	fprintf(f2, "wavecode_%d_%s=%.3f\n", i, "r",          r);
	fprintf(f2, "wavecode_%d_%s=%.3f\n", i, "g",          g);
	fprintf(f2, "wavecode_%d_%s=%.3f\n", i, "b",          b);
	fprintf(f2, "wavecode_%d_%s=%.3f\n", i, "a",          a);

    // READ THE CODE IN
    char prefix[64];
    sprintf(prefix, "wave_%d_init",      i); WriteCode(f2, i, m_szInit,     prefix);
    sprintf(prefix, "wave_%d_per_frame", i); WriteCode(f2, i, m_szPerFrame, prefix);
    sprintf(prefix, "wave_%d_per_point", i); WriteCode(f2, i, m_szPerPoint, prefix);

    if (!fOut)
	    fclose(f2); // [sic]

    return 1;
}

int  CShape::Export(FILE* fOut, const wchar_t *szFile, int i)
{
    FILE* f2 = fOut;
    if (!fOut)
    {
	    f2 = _wfopen(szFile, L"w");
        if (!f2) return 0;
	    //fprintf(f2, "[%s]\n", szSection);
    }

	fprintf(f2, "shapecode_%d_%s=%d\n", i, "enabled",    enabled);
	fprintf(f2, "shapecode_%d_%s=%d\n", i, "sides",      sides);
	fprintf(f2, "shapecode_%d_%s=%d\n", i, "additive",   additive);
	fprintf(f2, "shapecode_%d_%s=%d\n", i, "thickOutline",thickOutline);
	fprintf(f2, "shapecode_%d_bDrawBack=%d\n", i, bDrawBack);
	fprintf(f2, "shapecode_%d_%s=%d\n", i, "textured",   textured);
	fprintf(f2, "shapecode_%d_%s=%d\n", i, "num_inst",   instances);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "x",          x);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "y",          y);
	fprintf(f2, "shapecode_%d_%s=%.5f\n", i, "rad",        rad);
	fprintf(f2, "shapecode_%d_%s=%.5f\n", i, "ang",        ang);
	fprintf(f2, "shapecode_%d_%s=%.5f\n", i, "tex_ang",    tex_ang);
	fprintf(f2, "shapecode_%d_%s=%.5f\n", i, "tex_zoom",   tex_zoom);
	fprintf(f2, "shapecode_%d_tex_capture=%d\n", i, tex_capture);
    if (x_wrap_mode >= 0) fprintf(f2, "shapecode_%d_x_wrap_mode=%d\n", i, x_wrap_mode);
    if (y_wrap_mode >= 0) fprintf(f2, "shapecode_%d_y_wrap_mode=%d\n", i, y_wrap_mode);
	fprintf(f2, "shapecode_%d_tex_cx=%.6f\n", i, tex_cx);
	fprintf(f2, "shapecode_%d_tex_cy=%.6f\n", i, tex_cy);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "r",          r);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "g",          g);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "b",          b);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "a",          a);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "r2",         r2);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "g2",         g2);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "b2",         b2);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "a2",         a2);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "border_r",   border_r);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "border_g",   border_g);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "border_b",   border_b);
	fprintf(f2, "shapecode_%d_%s=%.3f\n", i, "border_a",   border_a);

    char prefix[64];
    sprintf(prefix, "shape_%d_init",      i); WriteCode(f2, i, m_szInit,     prefix);
    sprintf(prefix, "shape_%d_per_frame", i); WriteCode(f2, i, m_szPerFrame, prefix);
    //sprintf(prefix, "shape_%d_per_point", i); WriteCode(f2, i, m_szPerPoint, prefix);

    if (!fOut)
	    fclose(f2); // [sic]

    return 1;
}

template <size_t Capacity>
bool ReadCode(FILE* f, char (&text)[Capacity], const char* prefix)
{
    const bool complete = ReadPresetCode(text, prefix, LINEFEED_CONTROL_CHAR,
        [f](const char* key, char* line, int capacity) {
            GetFastString(key, "~!@#$", line, capacity, f);
        });
    if (!complete)
        g_plugin.AddError(L"Preset code exceeds its import buffer; the code was not loaded.",
                          6.0f, ERR_PRESET, true);
    return complete;
}


int CWave::Import(FILE* f, const wchar_t* szFile, int i)
{
    FILE* f2 = f;
    if (!f)
    {
	    f2 = _wfopen(szFile, L"rb");
        if (!f2) return 0;
        GetFast_CLEAR();
    }

    char buf[64];
    sprintf(buf, "wavecode_%d_%s", i, "enabled"   ); enabled    = GetFastInt  (buf, enabled   , f2);
    sprintf(buf, "wavecode_%d_%s", i, "samples"   ); samples    = GetFastInt  (buf, samples   , f2);
    sprintf(buf, "wavecode_%d_%s", i, "sep"       ); sep        = GetFastInt  (buf, sep       , f2);
    sprintf(buf, "wavecode_%d_%s", i, "bSpectrum" ); bSpectrum  = GetFastInt  (buf, bSpectrum , f2);
    sprintf(buf, "wavecode_%d_%s", i, "bUseDots"  ); bUseDots   = GetFastInt  (buf, bUseDots  , f2);
    sprintf(buf, "wavecode_%d_%s", i, "bDrawThick"); bDrawThick = GetFastInt  (buf, bDrawThick, f2);
    sprintf(buf, "wavecode_%d_bDrawBack", i); bDrawBack = GetFastInt(buf, 0, f2) != 0;
    sprintf(buf, "wavecode_%d_%s", i, "bAdditive" ); bAdditive  = GetFastInt  (buf, bAdditive , f2);
    sprintf(buf, "wavecode_%d_%s", i, "scaling"   ); scaling    = GetFastFloat(buf, scaling   , f2);
    sprintf(buf, "wavecode_%d_%s", i, "smoothing" ); smoothing  = GetFastFloat(buf, smoothing , f2);
    sprintf(buf, "wavecode_%d_%s", i, "r"         ); r          = GetFastFloat(buf, r         , f2);
    sprintf(buf, "wavecode_%d_%s", i, "g"         ); g          = GetFastFloat(buf, g         , f2);
    sprintf(buf, "wavecode_%d_%s", i, "b"         ); b          = GetFastFloat(buf, b         , f2);
    sprintf(buf, "wavecode_%d_%s", i, "a"         ); a          = GetFastFloat(buf, a         , f2);

    // READ THE CODE IN
    char prefix[64];
    sprintf(prefix, "wave_%d_init",      i); ReadCode(f2, m_szInit,     prefix);
    sprintf(prefix, "wave_%d_per_frame", i); ReadCode(f2, m_szPerFrame, prefix);
    sprintf(prefix, "wave_%d_per_point", i); ReadCode(f2, m_szPerPoint, prefix);

    if (!f)
	    fclose(f2); // [sic]

    return 1;
}

int  CShape::Import(FILE* f, const wchar_t* szFile, int i)
{
    FILE* f2 = f;
    if (!f)
    {
	    f2 = _wfopen(szFile, L"rb");
        if (!f2) return 0;
        GetFast_CLEAR();
    }

    char buf[64];
	sprintf(buf, "shapecode_%d_%s", i, "enabled"     ); enabled      = GetFastInt  (buf, enabled     , f2);
	sprintf(buf, "shapecode_%d_%s", i, "sides"       ); sides        = GetFastInt  (buf, sides       , f2);
	sprintf(buf, "shapecode_%d_%s", i, "additive"    ); additive     = GetFastInt  (buf, additive    , f2);
	sprintf(buf, "shapecode_%d_%s", i, "thickOutline"); thickOutline = GetFastInt  (buf, thickOutline, f2);
	sprintf(buf, "shapecode_%d_bDrawBack", i); bDrawBack = GetFastInt(buf, 0, f2) != 0;
	sprintf(buf, "shapecode_%d_%s", i, "textured"    ); textured     = GetFastInt  (buf, textured    , f2);
	sprintf(buf, "shapecode_%d_%s", i, "num_inst"    ); instances    = GetFastInt  (buf, instances   , f2);
	sprintf(buf, "shapecode_%d_%s", i, "x"           ); x            = GetFastFloat(buf, x           , f2);
	sprintf(buf, "shapecode_%d_%s", i, "y"           ); y            = GetFastFloat(buf, y           , f2);
	sprintf(buf, "shapecode_%d_%s", i, "rad"         ); rad          = GetFastFloat(buf, rad         , f2);
	sprintf(buf, "shapecode_%d_%s", i, "ang"         ); ang          = GetFastFloat(buf, ang         , f2);
	sprintf(buf, "shapecode_%d_%s", i, "tex_ang"     ); tex_ang      = GetFastFloat(buf, tex_ang     , f2);
	sprintf(buf, "shapecode_%d_%s", i, "tex_zoom"    ); tex_zoom     = GetFastFloat(buf, tex_zoom    , f2);
	sprintf(buf, "shapecode_%d_tex_capture", i); tex_capture = GetFastInt(buf, 1, f2) != 0;
    sprintf(buf, "shapecode_%d_x_wrap_mode", i); x_wrap_mode = GetFastInt(buf, -1, f2);
    sprintf(buf, "shapecode_%d_y_wrap_mode", i); y_wrap_mode = GetFastInt(buf, -1, f2);
    if (x_wrap_mode != -1) x_wrap_mode = NormalizeTextureWrap(x_wrap_mode);
    if (y_wrap_mode != -1) y_wrap_mode = NormalizeTextureWrap(y_wrap_mode);
	sprintf(buf, "shapecode_%d_tex_cx", i); tex_cx = GetFastFloat(buf, 0.5f, f2);
	sprintf(buf, "shapecode_%d_tex_cy", i); tex_cy = GetFastFloat(buf, 0.5f, f2);
	sprintf(buf, "shapecode_%d_%s", i, "r"           ); r            = GetFastFloat(buf, r           , f2);
	sprintf(buf, "shapecode_%d_%s", i, "g"           ); g            = GetFastFloat(buf, g           , f2);
	sprintf(buf, "shapecode_%d_%s", i, "b"           ); b            = GetFastFloat(buf, b           , f2);
	sprintf(buf, "shapecode_%d_%s", i, "a"           ); a            = GetFastFloat(buf, a           , f2);
	sprintf(buf, "shapecode_%d_%s", i, "r2"          ); r2           = GetFastFloat(buf, r2          , f2);
	sprintf(buf, "shapecode_%d_%s", i, "g2"          ); g2           = GetFastFloat(buf, g2          , f2);
	sprintf(buf, "shapecode_%d_%s", i, "b2"          ); b2           = GetFastFloat(buf, b2          , f2);
	sprintf(buf, "shapecode_%d_%s", i, "a2"          ); a2           = GetFastFloat(buf, a2          , f2);
	sprintf(buf, "shapecode_%d_%s", i, "border_r"    ); border_r     = GetFastFloat(buf, border_r    , f2);
	sprintf(buf, "shapecode_%d_%s", i, "border_g"    ); border_g     = GetFastFloat(buf, border_g    , f2);
	sprintf(buf, "shapecode_%d_%s", i, "border_b"    ); border_b     = GetFastFloat(buf, border_b    , f2);
	sprintf(buf, "shapecode_%d_%s", i, "border_a"    ); border_a     = GetFastFloat(buf, border_a    , f2);

    // READ THE CODE IN
    char prefix[64];
    sprintf(prefix, "shape_%d_init",      i); ReadCode(f2, m_szInit,     prefix);
    sprintf(prefix, "shape_%d_per_frame", i); ReadCode(f2, m_szPerFrame, prefix);

    if (!f)
	    fclose(f2); // [sic]

    return 1;
}

bool CState::Import(const wchar_t *szIniFile, float fTime, CState* pOldState, DWORD ApplyFlags)
{
    // Shader precaching imports into a temporary CState on a worker thread.
    // Serialize imports because preset parsing and EEL compilation also touch
    // plugin-wide state that is not safe to mutate concurrently.
    std::lock_guard<std::mutex> importLock(g_presetImportMutex);

    // if any ApplyFlags are missing, the settings will be copied from pOldState.  =)

    if (!pOldState)
        ApplyFlags = STATE_ALL;

    FILE* f = _wfopen(szIniFile, L"rb");
    if (!f)
        return false;

    if (ApplyFlags != STATE_ALL && this != pOldState)
    {
        // Copy the locked settings without taking ownership of the active preset's VMs.
        FreeVarsAndCode();
        const auto frameVm = m_pf_eel;
        const auto vertexVm = m_pv_eel;
        NSEEL_VMCTX waveFrameVm[MAX_CUSTOM_WAVES];
        NSEEL_VMCTX wavePointVm[MAX_CUSTOM_WAVES];
        NSEEL_VMCTX shapeFrameVm[MAX_CUSTOM_SHAPES];
        for (int i = 0; i < MAX_CUSTOM_WAVES; ++i) {
            waveFrameVm[i] = m_wave[i].m_pf_eel;
            wavePointVm[i] = m_wave[i].m_pp_eel;
        }
        for (int i = 0; i < MAX_CUSTOM_SHAPES; ++i)
            shapeFrameVm[i] = m_shape[i].m_pf_eel;

        memcpy(this, pOldState, sizeof(CState));

        m_pf_eel = frameVm;
        m_pv_eel = vertexVm;
        for (int i = 0; i < MAX_CUSTOM_WAVES; ++i) {
            m_wave[i].m_pf_eel = waveFrameVm[i];
            m_wave[i].m_pp_eel = wavePointVm[i];
        }
        for (int i = 0; i < MAX_CUSTOM_SHAPES; ++i)
            m_shape[i].m_pf_eel = shapeFrameVm[i];
        FreeVarsAndCode(false); // Clear borrowed code handles before recompiling.
    }

    // apply defaults for the stuff we will overwrite.
    Default(ApplyFlags);//RandomizePresetVars();

    GetFast_CLEAR();

    if ( (ApplyFlags & STATE_GENERAL) &&    // check for these 3 @ same time,
         (ApplyFlags & STATE_MOTION) &&     // so a preset switch w/ warp/comp lock
         (ApplyFlags & STATE_WAVE)        // updates the name, but mash-ups don't.
        )
    {
        m_fPresetStartTime = fTime;

	    // extract a description of the preset from the filename
	    {
		    // copy get the filename (without the path)
            const std::wstring_view path(szIniFile);
            const auto separator = path.find_last_of(L"\\/");
            const auto name = path.substr(separator == std::wstring_view::npos ? 0 : separator + 1);
            wcsncpy_s(m_szDesc, name.data(), _TRUNCATE);

		    // next remove the extension
		    RemoveExtension(m_szDesc);
	    }
    }

    int nMilkdropPresetVersion = GetFastInt("MILKDROP_PRESET_VERSION",100,f);
    //if (ApplyFlags != STATE_ALL)
    //    nMilkdropPresetVersion = CUR_MILKDROP_PRESET_VERSION;  //if we're mashing up, force it up to now


    int nWarpPSVersionInFile;
    int nCompPSVersionInFile;
    if (nMilkdropPresetVersion < 200) {
        nWarpPSVersionInFile = 0;
        nCompPSVersionInFile = 0;
    }
    else if (nMilkdropPresetVersion == 200) {
		if (g_plugin.m_IsAMD)
			nWarpPSVersionInFile = g_plugin.m_nMaxPSVersion_DX9;
		else
			nWarpPSVersionInFile = GetFastInt("PSVERSION", 2, f);

        nCompPSVersionInFile = nWarpPSVersionInFile;
    }
    else {
		if (g_plugin.m_IsAMD)
		{
			nWarpPSVersionInFile = g_plugin.m_nMaxPSVersion_DX9;
			nCompPSVersionInFile = g_plugin.m_nMaxPSVersion_DX9;
		}
		else
		{
			nWarpPSVersionInFile = GetFastInt("PSVERSION_WARP", 2, f);
			nCompPSVersionInFile = GetFastInt("PSVERSION_COMP", 2, f);
		}
    }

    // general:
    if (ApplyFlags & STATE_GENERAL)
    {
        m_fRating				= GetFastFloat("fRating",m_fRating,f);
	    m_fDecay                = GetFastFloat("fDecay",m_fDecay.eval(-1),f);
		m_fDecayR               = GetFastFloat("fDecayR",m_fDecayR.eval(-1),f);
	    m_fDecayG               = GetFastFloat("fDecayG",m_fDecayG.eval(-1),f);
	    m_fDecayB               = GetFastFloat("fDecayB",m_fDecayB.eval(-1),f);
		m_fFFTAttack			= GetFastFloat("FFTAttack", m_fFFTAttack.eval(-1), f);
		m_fFFTDecay				= GetFastFloat("FFTDecay", m_fFFTDecay.eval(-1), f);
	    m_fGammaAdj             = GetFastFloat("fGammaAdj" ,m_fGammaAdj.eval(-1),f);
	    m_fVideoEchoZoom        = GetFastFloat("fVideoEchoZoom",m_fVideoEchoZoom.eval(-1),f);
	    m_fVideoEchoAlpha       = GetFastFloat("fVideoEchoAlpha",m_fVideoEchoAlpha.eval(-1),f);
	    m_nVideoEchoOrientation = GetFastInt  ("nVideoEchoOrientation",m_nVideoEchoOrientation,f);
        m_nEchoWrapX = NormalizeTextureWrap(GetFastInt("nEchoWrap_x", -1, f));
        m_nEchoWrapY = NormalizeTextureWrap(GetFastInt("nEchoWrap_y", -1, f));
        m_bRedBlueStereo        = (GetFastInt ("bRedBlueStereo", m_bRedBlueStereo,f) != 0);
	    m_bBrighten				= (GetFastInt ("bBrighten",m_bBrighten	,f) != 0);
	    m_bDarken				= (GetFastInt ("bDarken"  ,m_bDarken	,f) != 0);
	    m_bSolarize				= (GetFastInt ("bSolarize",m_bSolarize	,f) != 0);
	    m_bInvert				= (GetFastInt ("bInvert"  ,m_bInvert	,f) != 0);
	    m_fShader               = GetFastFloat("fShader",m_fShader.eval(-1),f);
        m_fBlur1Min			= GetFastFloat("b1n",    m_fBlur1Min.eval(-1),f);
        m_fBlur2Min			= GetFastFloat("b2n",    m_fBlur2Min.eval(-1),f);
        m_fBlur3Min			= GetFastFloat("b3n",    m_fBlur3Min.eval(-1),f);
        m_fBlur1Max			= GetFastFloat("b1x",    m_fBlur1Max.eval(-1),f);
        m_fBlur2Max			= GetFastFloat("b2x",    m_fBlur2Max.eval(-1),f);
        m_fBlur3Max			= GetFastFloat("b3x",    m_fBlur3Max.eval(-1),f);
        m_fBlur1EdgeDarken  = GetFastFloat("b1ed",   m_fBlur1EdgeDarken.eval(-1),f);
    }

    // wave:
    if (ApplyFlags & STATE_WAVE)
    {
        for (double& value : w_values_from_wave)
            value = 0;

	    m_nWaveMode             = GetFastInt  ("nWaveMode",m_nWaveMode,f);
	    m_bAdditiveWaves		= (GetFastInt ("bAdditiveWaves",m_bAdditiveWaves,f) != 0);
	    m_bWaveDots		        = (GetFastInt ("bWaveDots",m_bWaveDots,f) != 0);
	    m_bWaveThick            = (GetFastInt ("bWaveThick",m_bWaveThick,f) != 0);
	    m_bModWaveAlphaByVolume	= (GetFastInt ("bModWaveAlphaByVolume",m_bModWaveAlphaByVolume,f) != 0);
	    m_bMaximizeWaveColor    = (GetFastInt ("bMaximizeWaveColor" ,m_bMaximizeWaveColor,f) != 0);
	    m_fWaveAlpha            = GetFastFloat("fWaveAlpha",m_fWaveAlpha.eval(-1),f);
	    m_fWaveScale            = GetFastFloat("fWaveScale",m_fWaveScale.eval(-1),f);
	    m_fWaveSmoothing        = GetFastFloat("fWaveSmoothing",m_fWaveSmoothing.eval(-1),f);
	    m_fWaveParam            = GetFastFloat("fWaveParam",m_fWaveParam.eval(-1),f);
	    m_fModWaveAlphaStart    = GetFastFloat("fModWaveAlphaStart",m_fModWaveAlphaStart.eval(-1),f);
	    m_fModWaveAlphaEnd      = GetFastFloat("fModWaveAlphaEnd",m_fModWaveAlphaEnd.eval(-1),f);
	    m_fWaveR				= GetFastFloat("wave_r",m_fRot.eval(-1),f);
	    m_fWaveG				= GetFastFloat("wave_g",m_fRot.eval(-1),f);
	    m_fWaveB				= GetFastFloat("wave_b",m_fRot.eval(-1),f);
	    m_fWaveX				= GetFastFloat("wave_x",m_fRot.eval(-1),f);
	    m_fWaveY				= GetFastFloat("wave_y",m_fRot.eval(-1),f);
	    m_fMvX				= GetFastFloat("nMotionVectorsX",  m_fMvX.eval(-1),f);
	    m_fMvY           	= GetFastFloat("nMotionVectorsY",  m_fMvY.eval(-1),f);
	    m_fMvDX				= GetFastFloat("mv_dx",  m_fMvDX.eval(-1),f);
	    m_fMvDY				= GetFastFloat("mv_dy",  m_fMvDY.eval(-1),f);
	    m_fMvL				= GetFastFloat("mv_l",   m_fMvL.eval(-1),f);
	    m_fMvR				= GetFastFloat("mv_r",   m_fMvR.eval(-1),f);
	    m_fMvG				= GetFastFloat("mv_g",   m_fMvG.eval(-1),f);
	    m_fMvB				= GetFastFloat("mv_b",   m_fMvB.eval(-1),f);
	    m_fMvA				= (GetFastInt ("bMotionVectorsOn",false,f) == 0) ? 0.0f : 1.0f; // for backwards compatibility
	    m_fMvA				= GetFastFloat("mv_a",   m_fMvA.eval(-1),f);
        for (int i=0; i<MAX_CUSTOM_WAVES; i++)
        {
            m_wave[i].Import(f, L"dummy_filename", i);
        }
        for (i=0; i<MAX_CUSTOM_SHAPES; i++)
        {
            m_shape[i].Import(f, L"dummy_filename", i);
        }
    }

    // motion:
    if (ApplyFlags & STATE_MOTION)
    {
	    m_fZoom					= GetFastFloat("zoom",m_fZoom.eval(-1),f);
	    m_fRot					= GetFastFloat("rot",m_fRot.eval(-1),f);
	    m_fRotCX				= GetFastFloat("cx",m_fRotCX.eval(-1),f);
	    m_fRotCY				= GetFastFloat("cy",m_fRotCY.eval(-1),f);
	    m_fXPush				= GetFastFloat("dx",m_fXPush.eval(-1),f);
	    m_fYPush				= GetFastFloat("dy",m_fYPush.eval(-1),f);
	    m_fWarpAmount			= GetFastFloat("warp",m_fWarpAmount.eval(-1),f);
	    m_fStretchX				= GetFastFloat("sx",m_fStretchX.eval(-1),f);
	    m_fStretchY				= GetFastFloat("sy",m_fStretchY.eval(-1),f);
        m_bTexWrap			    = (GetFastInt ("bTexWrap", m_bTexWrap,f) != 0);
        m_nWrapModeX = NormalizeTextureWrap(GetFastInt("nWrapMode_x", -1, f));
        m_nWrapModeY = NormalizeTextureWrap(GetFastInt("nWrapMode_y", -1, f));
	    m_bDarkenCenter			= (GetFastInt ("bDarkenCenter", m_bDarkenCenter,f) != 0);
	    m_fWarpAnimSpeed        = GetFastFloat("fWarpAnimSpeed",m_fWarpAnimSpeed,f);
	    m_fWarpScale            = GetFastFloat("fWarpScale",m_fWarpScale.eval(-1),f);
	    m_fZoomExponent         = GetFastFloat("fZoomExponent",m_fZoomExponent.eval(-1),f);
	    m_fOuterBorderSize	= GetFastFloat("ob_size",m_fOuterBorderSize.eval(-1),f);
	    m_fOuterBorderR		= GetFastFloat("ob_r",   m_fOuterBorderR.eval(-1),f);
	    m_fOuterBorderG		= GetFastFloat("ob_g",   m_fOuterBorderG.eval(-1),f);
	    m_fOuterBorderB		= GetFastFloat("ob_b",   m_fOuterBorderB.eval(-1),f);
	    m_fOuterBorderA		= GetFastFloat("ob_a",   m_fOuterBorderA.eval(-1),f);
	    m_fInnerBorderSize	= GetFastFloat("ib_size",m_fInnerBorderSize.eval(-1),f);
	    m_fInnerBorderR		= GetFastFloat("ib_r",   m_fInnerBorderR.eval(-1),f);
	    m_fInnerBorderG		= GetFastFloat("ib_g",   m_fInnerBorderG.eval(-1),f);
	    m_fInnerBorderB		= GetFastFloat("ib_b",   m_fInnerBorderB.eval(-1),f);
	    m_fInnerBorderA		= GetFastFloat("ib_a",   m_fInnerBorderA.eval(-1),f);
        //m_szPerFrameInit[0] = 0;
        //m_szPerFrameExpr[0] = 0;
        //m_szPerPixelExpr[0] = 0;
        ReadCode(f, m_szPerFrameInit, "per_frame_init_");
        ReadCode(f, m_szPerFrameExpr, "per_frame_");
        ReadCode(f, m_szPerPixelExpr, "per_pixel_");
    }

    // warp shader
    if (ApplyFlags & STATE_WARP)
    {
        //m_szWarpShadersText[0] = 0;
        if (!ReadCode(f, m_szWarpShadersText, "warp_")) {
            fclose(f);
            return false;
        }
        if (!m_szWarpShadersText[0])
			g_plugin.GenWarpPShaderText(m_szWarpShadersText, m_fDecay.eval(-1), m_fDecayR.eval(-1), m_fDecayG.eval(-1), m_fDecayB.eval(-1), m_bTexWrap);
        m_nWarpPSVersion = nWarpPSVersionInFile;
    }

    // comp shader
    if (ApplyFlags & STATE_COMP)
    {
        //m_szCompShadersText[0] = 0;
        if (!ReadCode(f, m_szCompShadersText, "comp_")) {
            fclose(f);
            return false;
        }
        if (!m_szCompShadersText[0])
            g_plugin.GenCompPShaderText(m_szCompShadersText, m_fGammaAdj.eval(-1), m_fVideoEchoAlpha.eval(-1), m_fVideoEchoZoom.eval(-1), m_nVideoEchoOrientation, m_fShader.eval(-1), m_bBrighten, m_bDarken, m_bSolarize, m_bInvert);
        m_nCompPSVersion = nCompPSVersionInFile;
    }

    m_nMaxPSVersion = max(m_nWarpPSVersion, m_nCompPSVersion);
    m_nMinPSVersion = min(m_nWarpPSVersion, m_nCompPSVersion);


	RecompileExpressions();

    fclose(f);

    return true;
}

void CState::GenDefaultWarpShader()
{
    if (m_nWarpPSVersion>0)
		g_plugin.GenWarpPShaderText(m_szWarpShadersText, m_fDecay.eval(-1), m_fDecayR.eval(-1), m_fDecayG.eval(-1), m_fDecayB.eval(-1), m_bTexWrap);
}
void CState::GenDefaultCompShader()
{
    if (m_nCompPSVersion>0)
        g_plugin.GenCompPShaderText(m_szCompShadersText, m_fGammaAdj.eval(-1), m_fVideoEchoAlpha.eval(-1), m_fVideoEchoZoom.eval(-1), m_nVideoEchoOrientation, m_fShader.eval(-1), m_bBrighten, m_bDarken, m_bSolarize, m_bInvert);
}

void CState::FreeVarsAndCode(bool bFree)
{
	// free the compiled expressions
	if (m_pf_codehandle)
	{
        if (bFree)
		    NSEEL_code_free(m_pf_codehandle);
		m_pf_codehandle = NULL;
	}
	if (m_pp_codehandle)
	{
        if (bFree)
    		NSEEL_code_free(m_pp_codehandle);
		m_pp_codehandle = NULL;
	}

    for (int i=0; i<MAX_CUSTOM_WAVES; i++)
    {
	    if (m_wave[i].m_pf_codehandle)
        {
            if (bFree)
                NSEEL_code_free(m_wave[i].m_pf_codehandle);
            m_wave[i].m_pf_codehandle = NULL;
        }
	    if (m_wave[i].m_pp_codehandle)
        {
            if (bFree)
                NSEEL_code_free(m_wave[i].m_pp_codehandle);
            m_wave[i].m_pp_codehandle = NULL;
        }
    }

    for (i=0; i<MAX_CUSTOM_SHAPES; i++)
    {
	    if (m_shape[i].m_pf_codehandle)
        {
            if (bFree)
                NSEEL_code_free(m_shape[i].m_pf_codehandle);
            m_shape[i].m_pf_codehandle = NULL;
        }
	    /*if (m_shape[i].m_pp_codehandle)
        {
            freeCode(m_shape[i].m_pp_codehandle);
            m_shape[i].m_pp_codehandle = NULL;
        }*/
    }

	// free our text version of the expressions? - no!
	//m_szPerFrameExpr[0] = 0;
	//m_szPerPixelExpr[0] = 0;

	// free the old variable names & reregister the built-in variables (since they got nuked too)
	RegisterBuiltInVariables(0xFFFFFFFF);
}

void CState::StripLinefeedCharsAndComments(char *src, char *dest)
{
	PrepareExpressionSource(src, dest);
}

// Writes to these names predate the beta waveform inputs. Keep them local
// to their equation context so legacy state can accumulate between calls.
static unsigned FindLocalWaveVariables(const char* code)
{
    const std::string source = LowercaseAscii(code);
    unsigned local = 0;
    for (size_t i = 0; i < source.size(); )
    {
        if (!IsIdentifierChar(source[i])) { ++i; continue; }
        const size_t start = i++;
        while (i < source.size() && IsIdentifierChar(source[i])) ++i;
        size_t next = source.find_first_not_of(" \t\r\n\v\f", i);
        if (next == std::string::npos) break;

        auto mark = [&](size_t begin, size_t end) {
            if (end - begin < 2 || end - begin > 3 ||
                (begin > 0 && source[begin - 1] == '.') ||
                source[begin] != 'w' || source[begin + 1] < '1' || source[begin + 1] > '9')
                return;

            unsigned number = source[begin + 1] - '0';
            if (end - begin == 3)
            {
                const char digit = source[begin + 2];
                if (digit < '0' || digit > '9')
                    return;
                number = number * 10 + (digit - '0');
            }
            if (number <= NUM_W_VAR)
                local |= 1u << (number - 1);
        };
        if (source[next] == '=' && source[next + 1] != '=')
            mark(start, i);
        else if (next + 1 < source.size() && strchr("+-*/%^&|", source[next]) && source[next + 1] == '=')
            mark(start, i);
        else if (source[next] == '(' && i - start == 6 && source.compare(start, 6, "assign") == 0)
        {
            const size_t lhs = source.find_first_not_of(" \t\r\n\v\f", next + 1);
            if (lhs != std::string::npos)
            {
                size_t lhsEnd = lhs;
                while (lhsEnd < source.size() && IsIdentifierChar(source[lhsEnd])) ++lhsEnd;
                const size_t comma = source.find_first_not_of(" \t\r\n\v\f", lhsEnd);
                if (comma != std::string::npos && source[comma] == ',')
                    mark(lhs, lhsEnd);
            }
        }
    }
    return local;
}

void CState::RecompileExpressions(int flags, int bReInit)
{
    // before we get started, if we redo the init code for the preset, we have to redo
    // other things too, because q1-q8 could change.
    if ((flags & RECOMPILE_PRESET_CODE) && bReInit)
    {
        flags |= RECOMPILE_WAVE_CODE;
        flags |= RECOMPILE_SHAPE_CODE;
    }

    // free old code handles
    if (flags & RECOMPILE_PRESET_CODE)
    {
	    if (m_pf_codehandle)
	    {
		    NSEEL_code_free(m_pf_codehandle);
		    m_pf_codehandle = NULL;
	    }
	    if (m_pp_codehandle)
	    {
		    NSEEL_code_free(m_pp_codehandle);
		    m_pp_codehandle = NULL;
	    }
    }
    if (flags & RECOMPILE_WAVE_CODE)
    {
        for (int i=0; i<MAX_CUSTOM_WAVES; i++)
        {
		    if (m_wave[i].m_pf_codehandle)
		    {
			    NSEEL_code_free(m_wave[i].m_pf_codehandle);
			    m_wave[i].m_pf_codehandle = NULL;
		    }
		    if (m_wave[i].m_pp_codehandle)
		    {
			    NSEEL_code_free(m_wave[i].m_pp_codehandle);
			    m_wave[i].m_pp_codehandle = NULL;
		    }
        }
    }
    if (flags & RECOMPILE_SHAPE_CODE)
    {
        for (int i=0; i<MAX_CUSTOM_SHAPES; i++)
        {
		    if (m_shape[i].m_pf_codehandle)
		    {
			    NSEEL_code_free(m_shape[i].m_pf_codehandle);
			    m_shape[i].m_pf_codehandle = NULL;
		    }
		    /*if (m_shape[i].m_pp_codehandle)
		    {
			    freeCode(m_shape[i].m_pp_codehandle);
			    m_shape[i].m_pp_codehandle = NULL;
		    }*/
        }
    }

    // if we're recompiling init code, clear vars to zero, and re-register built-in variables.
	if (bReInit)
	{
		RegisterBuiltInVariables(flags);

		// --- Reset monitor variable on recompile ---
		monitor_after_init_code = 0;
		*var_pf_monitor = 0;
		monitor2_after_init_code = *var_pf_monitor2 = 0;
		monitor3_after_init_code = *var_pf_monitor3 = 0;

		// --- Reset per-frame q variables on recompile ---
		for (int vi = 0; vi < NUM_Q_VAR; vi++)
		{
			q_values_after_init_code[vi] = 0;
			if (var_pf_q[vi]) *var_pf_q[vi] = 0;
		}

		// --- Reset custom shapes/waves q and t variables on recompile ---
		// --- SHAPE ---
		for (int i = 0; i < MAX_CUSTOM_SHAPES; i++)
		{
			for (vi = 0; vi < NUM_Q_VAR; vi++)
				if (m_shape[i].var_pf_q[vi]) *m_shape[i].var_pf_q[vi] = 0;

			for (vi = 0; vi < NUM_T_VAR; vi++)
			{
				m_shape[i].t_values_after_init_code[vi] = 0;
				if (m_shape[i].var_pf_t[vi]) *m_shape[i].var_pf_t[vi] = 0;
			}
		}

		// --- WAVE ---
		for (int i = 0; i < MAX_CUSTOM_WAVES; i++)
		{

			for (vi = 0; vi < NUM_Q_VAR; vi++)
				if (m_wave[i].var_pf_q[vi]) *m_wave[i].var_pf_q[vi] = 0;

			for (vi = 0; vi < NUM_T_VAR; vi++)
			{
				m_wave[i].t_values_after_init_code[vi] = 0;
				if (m_wave[i].var_pf_t[vi]) *m_wave[i].var_pf_t[vi] = 0;
			}
		}
	}

	// QUICK FIX: if the code strings ONLY have spaces and linefeeds, erase them,
	// because for some strange reason this causes errors in compileCode().
    int n2 = 3 + MAX_CUSTOM_WAVES*3 + MAX_CUSTOM_SHAPES*2;
	for (int n=0; n<n2; n++)
	{
		char *pOrig;
		switch(n)
		{
		case 0: pOrig = m_szPerFrameExpr; break;
		case 1: pOrig = m_szPerPixelExpr; break;
		case 2: pOrig = m_szPerFrameInit; break;
        default:
            if (n < 3 + 3*MAX_CUSTOM_WAVES)
            {
                int i = (n-3) / 3;
                int j = (n-3) % 3;
                switch(j)
                {
                case 0: pOrig = m_wave[i].m_szInit;     break;
                case 1: pOrig = m_wave[i].m_szPerFrame; break;
                case 2: pOrig = m_wave[i].m_szPerPoint; break;
                }
            }
            else
            {
                int i = (n-3-3*MAX_CUSTOM_WAVES) / 2;
                int j = (n-3-3*MAX_CUSTOM_WAVES) % 2;
                switch(j)
                {
                case 0: pOrig = m_shape[i].m_szInit;     break;
                case 1: pOrig = m_shape[i].m_szPerFrame; break;
                }
            }
		}
		char *p = pOrig;
		while (*p==' ' || *p==LINEFEED_CONTROL_CHAR) p++;
		if (*p == 0) pOrig[0] = 0;
	}

    // COMPILE NEW CODE.
	#ifndef _NO_EXPR_
    {
    	// clear any old error msg.:
    	//g_plugin.m_fShowUserMessageUntilThisTime = g_plugin.GetTime();

	    char buf[MAX_BIGSTRING_LEN*3];

        if (flags & RECOMPILE_PRESET_CODE)
        {
            // 1. compile AND EXECUTE preset init code
		    StripLinefeedCharsAndComments(m_szPerFrameInit, buf);
	        local_pf_w = FindLocalWaveVariables(buf);
	        if (buf[0] && bReInit)
	        {
		        NSEEL_CODEHANDLE	pf_codehandle_init;

			    if ( ! (pf_codehandle_init = CompileEelWithSoundFallback(m_pf_eel, buf)))
			    {
				    std::wstring message = BuildExpressionCompileError(m_szDesc, "preset_init", m_szPerFrameInit, buf, m_pf_eel);
				    g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);

                    for (int vi=0; vi<NUM_Q_VAR; vi++)
				        q_values_after_init_code[vi] = 0;
                    monitor_after_init_code = 0;
                    monitor2_after_init_code = 0;
                    monitor3_after_init_code = 0;
			    }
			    else
			    {
				    // now execute the code, save the values of q1..q32, and clean up the code!

                    // This state may be compiled asynchronously as m_pNewState.
                    // Populate the variables for the state being initialized,
                    // rather than whichever state is currently on screen.
                    g_plugin.LoadPerFrameEvallibVars(this);

				    NSEEL_code_execute(pf_codehandle_init);

                    for (int vi=0; vi<NUM_Q_VAR; vi++)
				        q_values_after_init_code[vi] = *var_pf_q[vi];
                    monitor_after_init_code = *var_pf_monitor;
                    monitor2_after_init_code = *var_pf_monitor2;
                    monitor3_after_init_code = *var_pf_monitor3;

				    NSEEL_code_free(pf_codehandle_init);
				    pf_codehandle_init = NULL;
			    }
	        }

            // 2. compile preset per-frame code
            StripLinefeedCharsAndComments(m_szPerFrameExpr, buf);
            local_pf_w |= FindLocalWaveVariables(buf);
	        if (buf[0])
	        {
			    if ( ! (m_pf_codehandle = CompileEelWithSoundFallback(m_pf_eel, buf)))
			    {
				    std::wstring message = BuildExpressionCompileError(m_szDesc, "per-frame", m_szPerFrameExpr, buf, m_pf_eel);
				    g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);
			    }
	        }

            // 3. compile preset per-pixel code
		    StripLinefeedCharsAndComments(m_szPerPixelExpr, buf);
	        local_pv_w = FindLocalWaveVariables(buf);
	        if (buf[0])
	        {
			    if ( ! (m_pp_codehandle = CompileEelWithSoundFallback(m_pv_eel, buf)))
			    {
				    std::wstring message = BuildExpressionCompileError(m_szDesc, "per-vertex", m_szPerPixelExpr, buf, m_pv_eel);
				    g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);
			    }
	        }

            //resetVars(NULL);
        }

        if (flags & RECOMPILE_WAVE_CODE)
        {
            for (int i=0; i<MAX_CUSTOM_WAVES; i++)
            {
                // 1. compile AND EXECUTE custom waveform init code
		        StripLinefeedCharsAndComments(m_wave[i].m_szInit, buf);
                m_wave[i].local_pf_w = FindLocalWaveVariables(buf);
	            if (buf[0] && bReInit)
                {
		            #ifndef _NO_EXPR_
		            {
		                NSEEL_CODEHANDLE	codehandle_temp;
			            if ( ! (codehandle_temp = CompileEelWithSoundFallback(m_wave[i].m_pf_eel, buf)))
			            {
				            char section[64];
				            sprintf(section, "wave %d init", i);
				            std::wstring message = BuildExpressionCompileError(m_szDesc, section, m_wave[i].m_szInit, buf, m_wave[i].m_pf_eel);
				            g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);

                            for (int vi=0; vi<NUM_Q_VAR; vi++)
                                *m_wave[i].var_pf_q[vi] = q_values_after_init_code[vi];
                            for (vi=0; vi<NUM_T_VAR; vi++)
				                m_wave[i].t_values_after_init_code[vi] = 0;
			            }
			            else
			            {
				            // now execute the code, save the values of t1..t8, and clean up the code!

                            g_plugin.LoadCustomWavePerFrameEvallibVars(this, i);
                                // note: q values at this point will actually be same as
                                //       q_values_after_init_code[], since no per-frame code
                                //       has actually been executed yet!

				            NSEEL_code_execute(codehandle_temp);

                            for (int vi=0; vi<NUM_T_VAR; vi++)
				                m_wave[i].t_values_after_init_code[vi] = *m_wave[i].var_pf_t[vi];

				            NSEEL_code_free(codehandle_temp);
				            codehandle_temp = NULL;
			            }
		            }
                    #endif
                }

                // 2. compile custom waveform per-frame code
		        StripLinefeedCharsAndComments(m_wave[i].m_szPerFrame, buf);
                m_wave[i].local_pf_w |= FindLocalWaveVariables(buf);
	            if (buf[0])
                {
		            #ifndef _NO_EXPR_
			            if ( ! (m_wave[i].m_pf_codehandle = CompileEelWithSoundFallback(m_wave[i].m_pf_eel, buf)))
			            {
				            char section[64];
				            sprintf(section, "wave %d per-frame", i);
				            std::wstring message = BuildExpressionCompileError(m_szDesc, section, m_wave[i].m_szPerFrame, buf, m_wave[i].m_pf_eel);
				            g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);
			            }
                    #endif
                }

                // 3. compile custom waveform per-point code
		        StripLinefeedCharsAndComments(m_wave[i].m_szPerPoint, buf);
                m_wave[i].local_pp_w = FindLocalWaveVariables(buf);
	            if (buf[0])
                {
			        if ( ! (m_wave[i].m_pp_codehandle = CompileEelWithSoundFallback(m_wave[i].m_pp_eel, buf)))
			        {
				        char section[64];
				        sprintf(section, "wave %d per-point", i);
				        std::wstring message = BuildExpressionCompileError(m_szDesc, section, m_wave[i].m_szPerPoint, buf, m_wave[i].m_pp_eel);
				        g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);
			        }
                }
            }
        }

        if (flags & RECOMPILE_SHAPE_CODE)
        {
            for (int i=0; i<MAX_CUSTOM_SHAPES; i++)
            {
                // 1. compile AND EXECUTE custom shape init code
		        StripLinefeedCharsAndComments(m_shape[i].m_szInit, buf);
                m_shape[i].local_pf_w = FindLocalWaveVariables(buf);
	            if (buf[0] && bReInit)
                {
		            #ifndef _NO_EXPR_
		            {
		                NSEEL_CODEHANDLE	codehandle_temp;
			            if ( ! (codehandle_temp = CompileEelWithSoundFallback(m_shape[i].m_pf_eel, buf)))
			            {
				            char section[64];
				            sprintf(section, "shape %d init", i);
				            std::wstring message = BuildExpressionCompileError(m_szDesc, section, m_shape[i].m_szInit, buf, m_shape[i].m_pf_eel);
				            g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);

                            for (int vi=0; vi<NUM_Q_VAR; vi++)
                                *m_shape[i].var_pf_q[vi] = q_values_after_init_code[vi];
                            for (vi=0; vi<NUM_T_VAR; vi++)
				                m_shape[i].t_values_after_init_code[vi] = 0;
			            }
			            else
			            {
				            // now execute the code, save the values of q1..q8, and clean up the code!

                            g_plugin.LoadCustomShapePerFrameEvallibVars(this, i, 0);
                                // note: q values at this point will actually be same as
                                //       q_values_after_init_code[], since no per-frame code
                                //       has actually been executed yet!

				            NSEEL_code_execute(codehandle_temp);

                            for (int vi=0; vi<NUM_T_VAR; vi++)
                                m_shape[i].t_values_after_init_code[vi] = *m_shape[i].var_pf_t[vi];

				            NSEEL_code_free(codehandle_temp);
				            codehandle_temp = NULL;
			            }
		            }
		            #endif
                }

                // 2. compile custom shape per-frame code
		        StripLinefeedCharsAndComments(m_shape[i].m_szPerFrame, buf);
                m_shape[i].local_pf_w |= FindLocalWaveVariables(buf);
	            if (buf[0])
                {
		            #ifndef _NO_EXPR_
			            if ( ! (m_shape[i].m_pf_codehandle = CompileEelWithSoundFallback(m_shape[i].m_pf_eel, buf)))
			            {
				            char section[64];
				            sprintf(section, "shape %d per-frame", i);
				            std::wstring message = BuildExpressionCompileError(m_szDesc, section, m_shape[i].m_szPerFrame, buf, m_shape[i].m_pf_eel);
				            g_plugin.AddError(message.data(), 6.0f, ERR_PRESET, true);
			            }
		            #endif
                }

                /*
                // 3. compile custom shape per-point code
		        StripLinefeedCharsAndComments(m_shape[i].m_szPerPoint, buf);
	            if (buf[0])
                {
                    resetVars(m_shape[i].m_pp_vars);
		            #ifndef _NO_EXPR_
			            if ( ! (m_shape[i].m_pp_codehandle = compileCode(buf)))
			            {
				            sprintf(g_plugin.m_szUserMessage, "warning: preset \"%s\": error in shape %d per-point code", m_szDesc, i);
				            g_plugin.m_fShowUserMessageUntilThisTime = g_plugin.GetTime() + 6.0f;
                            g_plugin.m_bUserMessageIsError = true;
			            }
		            #endif
                    resetVars(NULL);
                }
                */
            }
        }
    }
    #endif
}

void CState::RandomizePresetVars()
{
    m_rand_preset = DX11Vector4(FRAND, FRAND, FRAND, FRAND);

    int k = 0;
    do
    {
        for (int i=0; i<4; i++)
        {
            float xlate_mult = 1;//(j==0) ? 1 : 0;
            float rot_mult = 0.9f*powf(k/8.0f, 3.2f);
            m_xlate[k].x = (FRAND*2-1)*xlate_mult;
            m_xlate[k].y = (FRAND*2-1)*xlate_mult;
            m_xlate[k].z = (FRAND*2-1)*xlate_mult;
            m_rot_base[k].x = FRAND*6.28f;
            m_rot_base[k].y = FRAND*6.28f;
            m_rot_base[k].z = FRAND*6.28f;
            m_rot_speed[k].x = (FRAND*2-1)*rot_mult;
            m_rot_speed[k].y = (FRAND*2-1)*rot_mult;
            m_rot_speed[k].z = (FRAND*2-1)*rot_mult;
            k++;
        }
    }
    while (k < sizeof(m_xlate)/sizeof(m_xlate[0]));
}

CBlendableFloat::CBlendableFloat()
{
	m_bBlending  = false;
}

CBlendableFloat::~CBlendableFloat()
{
}

//--------------------------------------------------------------------------------

float CBlendableFloat::eval(float fTime)
{
	if (fTime < 0)
	{
		return val;
	}

	if (m_bBlending && (fTime > m_fBlendStartTime + m_fBlendDuration) || (fTime < m_fBlendStartTime))
	{
		m_bBlending = false;
	}

	if (!m_bBlending)
	{
		return val;
	}
	else
	{
		float mix = (fTime - m_fBlendStartTime) / m_fBlendDuration;
		return (m_fBlendFrom*(1.0f - mix) + val*mix);
	}
}

//--------------------------------------------------------------------------------

void CBlendableFloat::StartBlendFrom(CBlendableFloat *f_from, float fAnimTime, float fDuration)
{
	if (fDuration < 0.001f)
		return;

	m_fBlendFrom		= f_from->eval(fAnimTime);
	m_bBlending			= true;
	m_fBlendStartTime	= fAnimTime;
	m_fBlendDuration	= fDuration;
}
