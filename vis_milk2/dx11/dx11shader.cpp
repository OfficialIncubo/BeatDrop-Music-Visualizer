/*
  BeatDrop Direct3D 11 rendering layer: shader compilation, reflection,
  constant tables, vertex formats and the generated fixed-function shaders.
*/
#include "dx11impl.h"
#include "dx9legacy.h"
#include "../portable_dll_loader.h"
#include <stdio.h>
#include <algorithm>
#include <string>
#include <vector>
#include <new>

using Microsoft::WRL::ComPtr;

static D3D_FEATURE_LEVEL g_featureLevel = D3D_FEATURE_LEVEL_11_0;
void DX11SetFeatureLevel(D3D_FEATURE_LEVEL level) { g_featureLevel = level; }

const char* DX11ShaderTarget(bool vertex)
{
    if (g_featureLevel >= D3D_FEATURE_LEVEL_11_0) return vertex ? "vs_5_0" : "ps_5_0";
    if (g_featureLevel >= D3D_FEATURE_LEVEL_10_1) return vertex ? "vs_4_1" : "ps_4_1";
    return vertex ? "vs_4_0" : "ps_4_0";
}

SIZE_T DX11BytecodeSize(const void* code)
{
    // A DXBC container: "DXBC", a 16-byte checksum, a version word, then its total size.
    // Only the four bytes of the tag are read before it is known to be a
    // container, so any valid shader pointer is safe here.
    if (!code) return 0;
    const BYTE* bytes = static_cast<const BYTE*>(code);
    if (memcmp(bytes, "DXBC", 4) != 0) return 0;
    DWORD size = 0;
    memcpy(&size, bytes + 24, sizeof(size));
    return size >= 32 ? size : 0;
}

bool DX11CompilerPresent()
{
    static const bool present = BeatDropPortableDll::LoadGraphicsLibrary(L"d3dcompiler_47.dll") != nullptr;
    return present;
}

HRESULT DX11CompileInternal(const std::string& source, const char* entry, const char* target, ID3DBlob** code)
{
    if (!DX11CompilerPresent()) return D3DERR_NOTAVAILABLE;
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(source.data(), source.size(), nullptr, nullptr, nullptr, entry, target,
        D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, code, &errors);
    if (FAILED(hr)) DX11Log("internal shader failed: %s\n%s", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "", source.c_str());
    return hr;
}

// A plain block of memory. Made here, so that reading a cached shader needs no
// compiler library (the legacy Direct3D 9 path runs without d3dcompiler_47.dll).
namespace
{
    class MemoryBlob final : public ID3DBlob
    {
    public:
        explicit MemoryBlob(UINT bytes) : m_data(bytes) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
        {
            if (!object) return E_POINTER;
            if (iid == __uuidof(IUnknown) || iid == __uuidof(ID3DBlob))
            {
                *object = static_cast<ID3DBlob*>(this);
                AddRef();
                return S_OK;
            }
            *object = nullptr;
            return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&m_references)); }
        ULONG STDMETHODCALLTYPE Release() override
        {
            const LONG left = InterlockedDecrement(&m_references);
            if (!left) delete this;
            return static_cast<ULONG>(left);
        }
        LPVOID STDMETHODCALLTYPE GetBufferPointer() override { return m_data.data(); }
        SIZE_T STDMETHODCALLTYPE GetBufferSize() override { return m_data.size(); }
    private:
        ~MemoryBlob() = default;
        volatile LONG m_references = 1;
        std::vector<BYTE> m_data;
    };
}

HRESULT DX11CreateBuffer(UINT bytes, DX11Blob** buffer)
{
    if (!buffer) return D3DERR_INVALIDCALL;
    try { *buffer = new MemoryBlob(bytes); }
    catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Reflection
// ---------------------------------------------------------------------------
HRESULT DX11Reflect(const void* code, SIZE_T bytes, DX11ShaderInfo& info)
{
    if (!DX11CompilerPresent()) return D3DERR_NOTAVAILABLE;
    ComPtr<ID3D11ShaderReflection> reflection;
    HRESULT hr = D3DReflect(code, bytes, IID_PPV_ARGS(&reflection));
    if (FAILED(hr)) return hr;
    D3D11_SHADER_DESC desc = {};
    reflection->GetDesc(&desc);
    info = DX11ShaderInfo();
    info.vertex = D3D11_SHVER_GET_TYPE(desc.Version) == D3D11_SHVER_VERTEX_SHADER;

    // Constants: the used members of the global constant buffer.
    for (UINT b = 0; b < desc.ConstantBuffers; b++)
    {
        ID3D11ShaderReflectionConstantBuffer* buffer = reflection->GetConstantBufferByIndex(b);
        D3D11_SHADER_BUFFER_DESC bufferDesc = {};
        if (FAILED(buffer->GetDesc(&bufferDesc)) || strcmp(bufferDesc.Name, "$Globals") != 0) continue;
        info.bufferBytes = (bufferDesc.Size + 15) & ~15u;
        for (UINT v = 0; v < bufferDesc.Variables; v++)
        {
            ID3D11ShaderReflectionVariable* variable = buffer->GetVariableByIndex(v);
            D3D11_SHADER_VARIABLE_DESC variableDesc = {};
            D3D11_SHADER_TYPE_DESC typeDesc = {};
            if (FAILED(variable->GetDesc(&variableDesc)) || !(variableDesc.uFlags & D3D_SVF_USED)) continue;
            variable->GetType()->GetDesc(&typeDesc);
            DX11ShaderParam param;
            param.name = variableDesc.Name;
            param.set = typeDesc.Type == D3D_SVT_BOOL ? D3DXRS_BOOL : typeDesc.Type == D3D_SVT_INT ? D3DXRS_INT4 : D3DXRS_FLOAT4;
            param.cls = static_cast<D3DXPARAMETER_CLASS>(typeDesc.Class);
            param.offset = variableDesc.StartOffset;
            param.bytes = variableDesc.Size;
            param.rows = typeDesc.Rows;
            param.columns = typeDesc.Columns;
            param.elements = typeDesc.Elements ? typeDesc.Elements : 1;
            info.params.push_back(param);
        }
    }

    // Samplers. Old-style "sampler2D name" becomes a sampler and a texture of
    // the same name; the texture slot is wherever the compiler packed it.
    std::vector<D3D11_SHADER_INPUT_BIND_DESC> textures;
    for (UINT r = 0; r < desc.BoundResources; r++)
    {
        D3D11_SHADER_INPUT_BIND_DESC bind = {};
        if (SUCCEEDED(reflection->GetResourceBindingDesc(r, &bind)) && bind.Type == D3D_SIT_TEXTURE) textures.push_back(bind);
    }
    UINT ordinal = 0;
    for (UINT r = 0; r < desc.BoundResources; r++)
    {
        D3D11_SHADER_INPUT_BIND_DESC bind = {};
        if (FAILED(reflection->GetResourceBindingDesc(r, &bind)) || bind.Type != D3D_SIT_SAMPLER) continue;
        DX11ShaderParam param;
        param.name = bind.Name;
        param.set = D3DXRS_SAMPLER;
        param.cls = D3DXPC_OBJECT;
        param.samplerSlot = bind.BindPoint;
        param.textureSlot = bind.BindPoint;
        bool paired = false;
        for (const auto& texture : textures)
            if (strcmp(texture.Name, bind.Name) == 0) { param.textureSlot = texture.BindPoint; paired = true; break; }
        if (!paired && ordinal < textures.size()) param.textureSlot = textures[ordinal].BindPoint;
        ordinal++;
        info.params.push_back(param);
    }

    auto readSignature = [&](bool inputs)
    {
        const UINT count = inputs ? desc.InputParameters : desc.OutputParameters;
        for (UINT i = 0; i < count; i++)
        {
            D3D11_SIGNATURE_PARAMETER_DESC parameter = {};
            const HRESULT got = inputs ? reflection->GetInputParameterDesc(i, &parameter) : reflection->GetOutputParameterDesc(i, &parameter);
            if (FAILED(got)) continue;
            DX11ShaderInfo::Link link;
            link.semantic = parameter.SemanticName;
            for (char& c : link.semantic) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
            link.index = parameter.SemanticIndex;
            link.reg = parameter.Register;
            link.mask = parameter.Mask;
            link.system = parameter.SystemValueType != D3D_NAME_UNDEFINED;
            if (parameter.SystemValueType == D3D_NAME_POSITION) link.semantic = "SV_POSITION"; // whatever the source called it
            (inputs ? info.inputs : info.outputs).push_back(link);
        }
    };
    readSignature(true);
    readSignature(false);

    // The Direct3D 9 constant table lists its entries by name, capitals first. MilkDrop
    // walks that list to load a preset's pictures and stops at the first one it cannot
    // load, so the order decides which of the others are left unset.
    std::stable_sort(info.params.begin(), info.params.end(),
        [](const DX11ShaderParam& left, const DX11ShaderParam& right) { return strcmp(left.name.c_str(), right.name.c_str()) < 0; });
    return S_OK;
}

// ---------------------------------------------------------------------------
// Compilation
// ---------------------------------------------------------------------------
HRESULT DX9ReadConstantTable(const void* code, DX11ShaderInfo& info); // dx9backend.cpp

HRESULT DX11GetShaderConstantTable(const void* code, DX11ConstantTable** table)
{
    if (!table) return D3DERR_INVALIDCALL;
    *table = nullptr;
    if (DX11UsingDirect3D9())
    {
        DX11ConstantTable* result = new DX11ConstantTable();
        const HRESULT hr = DX9ReadConstantTable(code, result->m_info);
        if (FAILED(hr))
        {
            result->Release();
            return hr;
        }
        *table = result;
        return D3D_OK;
    }
    const SIZE_T bytes = DX11BytecodeSize(code);
    if (!bytes) return D3DERR_INVALIDCALL;
    DX11ConstantTable* result = new DX11ConstantTable();
    const HRESULT hr = DX11Reflect(code, bytes, result->m_info);
    if (FAILED(hr))
    {
        result->Release();
        return hr;
    }
    *table = result;
    return D3D_OK;
}

// The source with every comment turned into spaces, so positions stay the same.
static std::string WithoutComments(const std::string& source)
{
    std::string plain = source;
    for (size_t i = 0; i + 1 < plain.size(); )
    {
        if (plain[i] == '/' && plain[i + 1] == '/')
        {
            while (i < plain.size() && plain[i] != '\n') plain[i++] = ' ';
        }
        else if (plain[i] == '/' && plain[i + 1] == '*')
        {
            while (i < plain.size() && !(plain[i] == '*' && i + 1 < plain.size() && plain[i + 1] == '/'))
            {
                if (plain[i] != '\n' && plain[i] != '\r') plain[i] = ' ';
                i++;
            }
            if (i + 1 < plain.size()) { plain[i] = ' '; plain[i + 1] = ' '; i += 2; }
        }
        else i++;
    }
    return plain;
}

static bool IsWord(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The old compiler brought a new variable into scope only after its
// initialiser, so "float aspect = aspect.x / aspect.y;" and
// "float3 max = max(a, b);" read the outer meaning of the name. The current
// compiler reads the new, still empty variable. Computing the value under a
// spare name first gives the old result.
static bool FixSelfInitialisers(std::string& source)
{
    const std::string plain = WithoutComments(source);
    struct Edit { size_t typeAt, initFrom, initTo; std::string type; };
    std::vector<Edit> edits;
    const size_t n = plain.size();
    for (size_t i = 0; i < n; )
    {
        if (!IsWord(plain[i])) { i++; continue; }
        const size_t start = i;
        while (i < n && IsWord(plain[i])) i++;
        const std::string type = plain.substr(start, i - start);
        const bool isType = type.compare(0, 5, "float") == 0 || type.compare(0, 4, "half") == 0 || type.compare(0, 3, "int") == 0 ||
            type.compare(0, 4, "bool") == 0 || type == "double" || type == "vector" || type == "matrix";
        if (!isType) continue;
        // Only a statement of its own: after ; { } or a preprocessor line, or at the very start.
        size_t before = start;
        while (before > 0 && isspace(static_cast<unsigned char>(plain[before - 1]))) before--;
        if (before > 0 && plain[before - 1] != ';' && plain[before - 1] != '{' && plain[before - 1] != '}')
        {
            size_t line = plain.rfind('\n', before - 1);
            line = line == std::string::npos ? 0 : line + 1;
            while (line < before && isspace(static_cast<unsigned char>(plain[line]))) line++;
            if (plain[line] != '#') continue;
        }
        size_t j = i;
        while (j < n && isspace(static_cast<unsigned char>(plain[j]))) j++;
        if (j == i || j >= n || !IsWord(plain[j]) || isdigit(static_cast<unsigned char>(plain[j]))) continue;
        const size_t nameAt = j;
        while (j < n && IsWord(plain[j])) j++;
        const std::string name = plain.substr(nameAt, j - nameAt);
        while (j < n && isspace(static_cast<unsigned char>(plain[j]))) j++;
        if (j + 1 >= n || plain[j] != '=' || plain[j + 1] == '=') continue;
        const size_t initFrom = j + 1;
        int depth = 0;
        bool plainStatement = true;
        size_t k = initFrom;
        for (; k < n; k++)
        {
            const char c = plain[k];
            if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') depth--;
            else if (c == ';' && depth == 0) break;
            else if ((c == ',' && depth == 0) || c == '{' || c == '}') { plainStatement = false; break; }
        }
        if (!plainStatement || k >= n || depth != 0) continue;
        bool usesItself = false;
        for (size_t at = plain.find(name, initFrom); at != std::string::npos && at < k; at = plain.find(name, at + 1))
        {
            const char left = plain[at - 1];
            const bool whole = !IsWord(left) && left != '.' && (at + name.size() >= n || !IsWord(plain[at + name.size()]));
            if (whole && at + name.size() <= k) { usesItself = true; break; }
        }
        if (usesItself) edits.push_back({ start, initFrom, k, type });
        i = k;
    }
    for (size_t e = edits.size(); e-- > 0; )
    {
        const Edit& edit = edits[e];
        char spare[32];
        sprintf_s(spare, "bd_outer_%u", static_cast<unsigned>(e));
        const std::string init = source.substr(edit.initFrom, edit.initTo - edit.initFrom);
        source.replace(edit.initFrom, edit.initTo - edit.initFrom, std::string(" ") + spare);
        source.insert(edit.typeAt, edit.type + " " + spare + " =" + init + "; ");
    }
    return !edits.empty();
}

// A variable named like a built-in function ("float pow = ...;") hid that
// function only where the name was not called; the current compiler refuses
// every later call. Renaming the uses that are not calls restores the function.
static bool RenameVariable(std::string& source, const std::string& name)
{
    const std::string plain = WithoutComments(source);
    std::vector<size_t> places;
    for (size_t at = plain.find(name); at != std::string::npos; at = plain.find(name, at + 1))
    {
        if (at > 0 && (IsWord(plain[at - 1]) || plain[at - 1] == '.')) continue;
        size_t after = at + name.size();
        if (after < plain.size() && IsWord(plain[after])) continue;
        while (after < plain.size() && isspace(static_cast<unsigned char>(plain[after]))) after++;
        if (after < plain.size() && plain[after] == '(') continue; // a call
        places.push_back(at + name.size());
    }
    for (size_t i = places.size(); i-- > 0; ) source.insert(places[i], "_var");
    return !places.empty();
}

// Direct3D 9 joined vertex shader outputs to pixel shader inputs by semantic
// name. Direct3D 11 joins them by register, in the order they are declared, and
// a pixel shader never declares the position. So a vertex shader written as
// "out float4 pos : POSITION, out float4 color : COLOR, ..." would hand every
// value to the wrong input. Moving the position to the end of the entry
// function's parameters lines the rest up again without touching the file.
static bool MovePositionOutputLast(std::string& source, const char* function)
{
    // Work on a copy with the comments blanked out; they may hold commas and brackets.
    const std::string plain = WithoutComments(source);
    auto word = IsWord;
    const size_t nameLength = strlen(function);
    for (size_t at = plain.find(function); at != std::string::npos; at = plain.find(function, at + 1))
    {
        if ((at > 0 && word(plain[at - 1])) || (at + nameLength < plain.size() && word(plain[at + nameLength]))) continue;
        size_t open = at + nameLength;
        while (open < plain.size() && isspace(static_cast<unsigned char>(plain[open]))) open++;
        if (open >= plain.size() || plain[open] != '(') continue;
        // The matching bracket, and the commas between the parameters.
        std::vector<size_t> cuts;
        int depth = 0;
        size_t close = std::string::npos;
        for (size_t i = open; i < plain.size(); i++)
        {
            if (plain[i] == '(') depth++;
            else if (plain[i] == ')') { if (--depth == 0) { close = i; break; } }
            else if (plain[i] == ',' && depth == 1) cuts.push_back(i);
        }
        if (close == std::string::npos) return false;
        size_t after = close + 1;
        while (after < plain.size() && isspace(static_cast<unsigned char>(plain[after]))) after++;
        if (after >= plain.size() || (plain[after] != '{' && plain[after] != ':')) continue; // a call, not the definition
        std::vector<std::string> params;
        size_t from = open + 1;
        for (size_t cut : cuts) { params.push_back(plain.substr(from, cut - from)); from = cut + 1; }
        params.push_back(plain.substr(from, close - from));
        int position = -1;
        for (size_t i = 0; i < params.size(); i++)
        {
            std::string upper = params[i];
            for (char& c : upper) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
            const size_t colon = upper.find(':');
            if (colon == std::string::npos) continue;
            size_t out = upper.find("OUT");
            const bool isOut = out != std::string::npos && out < colon && (out == 0 || !word(upper[out - 1])) && !word(upper[out + 3]);
            const bool isPosition = upper.find("POSITION", colon) != std::string::npos;
            if (isOut && isPosition) position = static_cast<int>(i);
        }
        if (position < 0 || position == static_cast<int>(params.size()) - 1) return false;
        std::string moved = params[position];
        params.erase(params.begin() + position);
        params.push_back(moved);
        std::string list;
        for (size_t i = 0; i < params.size(); i++)
        {
            if (i) list += ",";
            list += params[i];
        }
        source = source.substr(0, open + 1) + list + source.substr(close);
        return true;
    }
    return false;
}

// Two more habits of Direct3D 9 shaders that current HLSL refuses, mended from
// the compiler's own error list ("file(line,column...): error Xnnnn: ..."):
//   X3691  static float3 p = floor(x);   a static local initialised from a parameter
//          -> "static" is dropped, which is what the old compiler did in effect
//   X4555  bool flag; ... flag = n > 0;  a global bool, now a read-only uniform, is assigned
//          -> the global becomes "static bool"
static bool FixFromErrorList(std::string& source, const std::string& message)
{
    auto isWord = [](char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    auto lineStart = [&source](UINT line) -> size_t
    {
        size_t pos = 0;
        for (UINT i = 1; i < line; i++)
        {
            pos = source.find('\n', pos);
            if (pos == std::string::npos) return pos;
            pos++;
        }
        return pos;
    };
    bool changed = false;
    std::vector<std::string> globals;
    std::vector<UINT> staticLines;
    for (size_t at = 0; (at = message.find("): error X", at)) != std::string::npos; at += 10)
    {
        const bool isStatic = message.compare(at + 9, 5, "X3691") == 0;
        if (!isStatic && message.compare(at + 9, 5, "X4555") != 0) continue;
        const size_t open = message.rfind('(', at);
        if (open == std::string::npos) continue;
        UINT line = 0, column = 0;
        if (sscanf_s(message.c_str() + open, "(%u,%u", &line, &column) != 2 || !line || !column) continue;
        if (isStatic) { staticLines.push_back(line); continue; }
        size_t pos = lineStart(line);
        if (pos == std::string::npos || pos + column - 1 >= source.size()) continue;
        pos += column - 1;
        size_t end = pos;
        while (end < source.size() && isWord(source[end])) end++;
        if (end > pos) globals.push_back(source.substr(pos, end - pos));
    }
    for (UINT line : staticLines)
    {
        const size_t begin = lineStart(line);
        if (begin == std::string::npos) continue;
        size_t end = source.find('\n', begin);
        if (end == std::string::npos) end = source.size();
        for (size_t pos = begin; (pos = source.find("static", pos)) != std::string::npos && pos + 6 <= end; pos += 6)
        {
            if ((pos > 0 && isWord(source[pos - 1])) || (pos + 6 < source.size() && isWord(source[pos + 6]))) continue;
            source.replace(pos, 6, "      "); // same length, so the other line and column numbers still hold
            changed = true;
        }
    }
    for (const std::string& name : globals)
    {
        // Find "bool ... name ... ;" outside any braces, with comments blanked
        // so that a brace or a "bool" inside one does not count.
        const std::string plain = WithoutComments(source);
        int depth = 0;
        for (size_t pos = 0; pos < plain.size(); pos++)
        {
            const char c = plain[pos];
            if (c == '{') depth++;
            else if (c == '}') depth--;
            if (depth != 0 || plain.compare(pos, 4, "bool") != 0) continue;
            if ((pos > 0 && isWord(plain[pos - 1])) || (pos + 4 < plain.size() && isWord(plain[pos + 4]))) continue;
            const size_t end = plain.find_first_of(";(){}", pos);
            if (end == std::string::npos || plain[end] != ';') continue;
            bool named = false;
            for (size_t n = pos + 4; (n = plain.find(name, n)) != std::string::npos && n < end; n += name.size())
                if (!isWord(plain[n - 1]) && !isWord(plain[n + name.size()])) { named = true; break; }
            if (!named) continue;
            size_t before = pos;
            while (before > 0 && isspace(static_cast<unsigned char>(plain[before - 1]))) before--;
            if (before >= 6 && plain.compare(before - 6, 6, "static") == 0) break;
            source.insert(pos, "static ");
            changed = true;
            break;
        }
    }
    return changed;
}

// "ret /= float3(0.5, 0, 2.8);" and "x / 0.0": MilkDrop's Direct3D 9 compiler took
// 1/0 in a constant as 0, so the red channel there came out 0. Current HLSL makes
// it infinity (an error on shader models 2 and 3, a different picture on 5). A zero
// in a written-out divisor becomes a very large number, which gives 0 again.
// MilkDrop 3.37 and its presets' "Color Mode" lines rely on this.
static bool FixZeroDivisors(std::string& source)
{
    bool changed = false;
    auto isZero = [](const std::string& item)
    {
        return item.find('0') != std::string::npos && item.find_first_not_of(" \t-0.f") == std::string::npos;
    };
    // Comments are blanked in this copy, which keeps every position, so a "/" or a
    // bracket inside a comment is never taken for code. Each replacement is made in
    // both strings to keep them in step.
    std::string plain = WithoutComments(source);
    auto replace = [&](size_t pos, size_t count, const std::string& with)
    {
        source.replace(pos, count, with);
        plain.replace(pos, count, with);
        changed = true;
    };
    for (size_t slash = 0; (slash = plain.find('/', slash)) != std::string::npos; slash++)
    {
        size_t pos = slash + 1;
        if (pos < plain.size() && plain[pos] == '=') pos++;
        while (pos < plain.size() && (plain[pos] == ' ' || plain[pos] == '\t')) pos++;
        if (plain.compare(pos, 5, "float") == 0)
        {
            // A constructor: each of its own arguments that is a plain zero. Arguments
            // of a call inside it, as in float3(f(x, 0), 1, 1), are left alone.
            pos = plain.find_first_not_of("float1234", pos);
            if (pos == std::string::npos || plain[pos] != '(') continue;
            std::vector<std::pair<size_t, size_t>> items; // start and length of each argument
            size_t start = pos + 1, at = pos + 1;
            int depth = 0;
            bool closed = false;
            for (; at < plain.size(); at++)
            {
                const char c = plain[at];
                if (c == ';' || c == '{' || c == '}') break;
                if (c == '(') depth++;
                else if (c == ')' && depth > 0) depth--;
                else if ((c == ')' || c == ',') && depth == 0)
                {
                    items.push_back({ start, at - start });
                    start = at + 1;
                    if (c == ')') { closed = true; break; }
                }
            }
            if (!closed) continue;
            // Last argument first, so the earlier positions stay valid.
            for (size_t i = items.size(); i-- > 0;)
                if (isZero(plain.substr(items[i].first, items[i].second))) replace(items[i].first, items[i].second, "1e30");
        }
        else
        {
            // A bare number: 0, 0.0, 0.0f and so on, but not 0.5 or 0x10.
            size_t end = pos;
            while (end < plain.size() && (isdigit(static_cast<unsigned char>(plain[end])) || plain[end] == '.')) end++;
            if (end == pos) continue;
            size_t after = end;
            if (after < plain.size() && plain[after] == 'f') after++;
            if (after < plain.size() && (isalnum(static_cast<unsigned char>(plain[after])) || plain[after] == '_')) continue;
            if (!isZero(plain.substr(pos, end - pos))) continue;
            replace(pos, after - pos, "1e30");
        }
    }
    return changed;
}

// Set by the Direct3D 9 backend: the card runs pixel shader model 3.
static bool g_ninePixelShader3 = false;
void DX9SetPixelShader3(bool supported) { g_ninePixelShader3 = supported; }

// smoothstep(a, a, x) divides by zero. Current HLSL folds that into an infinity
// literal, which shader models 2 and 3 refuse (error X4579). The Direct3D 9
// compiler (D3DX) took 1/0 in a constant as 0, so there smoothstep(a, a, x) was 0,
// x / float3(0, 2, 3) left 0 in the first channel and pow(0, y) was 0. The mends
// below give the same results. Only a zero range is touched: smoothstep(1, 0, x),
// the reversed form, stays as it is.
static const char kGuardedSmoothstep[] =
    "float bd_ss(float bd_a,float bd_b,float bd_x){float bd_d=bd_b-bd_a;bd_d=abs(bd_d)<1e-20?1e30:bd_d;float bd_t=saturate((bd_x-bd_a)/bd_d);return bd_t*bd_t*(3-2*bd_t);} "
    "float2 bd_ss(float2 bd_a,float2 bd_b,float2 bd_x){float2 bd_d=bd_b-bd_a;bd_d=abs(bd_d)<1e-20?1e30:bd_d;float2 bd_t=saturate((bd_x-bd_a)/bd_d);return bd_t*bd_t*(3-2*bd_t);} "
    "float3 bd_ss(float3 bd_a,float3 bd_b,float3 bd_x){float3 bd_d=bd_b-bd_a;bd_d=abs(bd_d)<1e-20?1e30:bd_d;float3 bd_t=saturate((bd_x-bd_a)/bd_d);return bd_t*bd_t*(3-2*bd_t);} "
    "float4 bd_ss(float4 bd_a,float4 bd_b,float4 bd_x){float4 bd_d=bd_b-bd_a;bd_d=abs(bd_d)<1e-20?1e30:bd_d;float4 bd_t=saturate((bd_x-bd_a)/bd_d);return bd_t*bd_t*(3-2*bd_t);} ";

// pow(0, y) with a base the compiler has folded to a constant zero is the same
// trouble: log(0) becomes an infinity literal. The guarded version keeps the base
// just above zero, so the result is still (very nearly) zero.
static const char kGuardedPow[] =
    "float bd_pow(float bd_x,float bd_y){return exp(bd_y*log(max(bd_x,1e-30)));} "
    "float2 bd_pow(float2 bd_x,float2 bd_y){return exp(bd_y*log(max(bd_x,1e-30)));} "
    "float3 bd_pow(float3 bd_x,float3 bd_y){return exp(bd_y*log(max(bd_x,1e-30)));} "
    "float4 bd_pow(float4 bd_x,float4 bd_y){return exp(bd_y*log(max(bd_x,1e-30)));} ";

// Direct3D 9 shader code takes the absolute value of what goes into a square
// root, a logarithm and the base of a power, so sqrt(-x) there is sqrt(x).
// Direct3D 11 gives not-a-number instead, which the feedback then spreads until
// the picture is black. Presets rely on the old rule, so for Direct3D 11 the
// argument is wrapped: sqrt(a) becomes sqrt(abs(a)), pow(a, b) becomes
// pow(abs(a), b). The arcsine and arccosine there are built on that square root:
// acos(x) is a polynomial in |x| times sqrt(|1 - |x||), which stays finite outside
// -1..1 and goes on along that curve. Presets feed them brighter values than 1 and
// show the result, so asin and acos go to helpers with the same formula.
// No line is added or removed.
static void InsertHelpers(std::string& source, const char* helpers);
static const char kNineArc[] =
    "float bd_acos(float bd_x){float bd_t=abs(bd_x);float bd_r=(((-0.0187293*bd_t+0.0742610)*bd_t-0.2121144)*bd_t+1.5707288)*sqrt(abs(1-bd_t));return bd_x<0?3.14159265-bd_r:bd_r;} "
    "float bd_asin(float bd_x){return 1.5707963-bd_acos(bd_x);} "
    "float2 bd_acos(float2 bd_x){float2 bd_t=abs(bd_x);float2 bd_r=(((-0.0187293*bd_t+0.0742610)*bd_t-0.2121144)*bd_t+1.5707288)*sqrt(abs(1-bd_t));return bd_x<0?3.14159265-bd_r:bd_r;} "
    "float2 bd_asin(float2 bd_x){return 1.5707963-bd_acos(bd_x);} "
    "float3 bd_acos(float3 bd_x){float3 bd_t=abs(bd_x);float3 bd_r=(((-0.0187293*bd_t+0.0742610)*bd_t-0.2121144)*bd_t+1.5707288)*sqrt(abs(1-bd_t));return bd_x<0?3.14159265-bd_r:bd_r;} "
    "float3 bd_asin(float3 bd_x){return 1.5707963-bd_acos(bd_x);} "
    "float4 bd_acos(float4 bd_x){float4 bd_t=abs(bd_x);float4 bd_r=(((-0.0187293*bd_t+0.0742610)*bd_t-0.2121144)*bd_t+1.5707288)*sqrt(abs(1-bd_t));return bd_x<0?3.14159265-bd_r:bd_r;} "
    "float4 bd_asin(float4 bd_x){return 1.5707963-bd_acos(bd_x);} ";

// A reciprocal as Direct3D 9 shader code computes it: 1/0 is the largest number
// rather than infinity, so a later "times zero" gives 0 and not not-a-number.
static const char kNineReciprocal[] =
    "float bd_rcp(float bd_x){return clamp(1/bd_x,-3.4e38,3.4e38);} "
    "float bd_rcp(int bd_x){return clamp(1/(float)bd_x,-3.4e38,3.4e38);} "
    "float2 bd_rcp(float2 bd_x){return clamp(1/bd_x,-3.4e38,3.4e38);} "
    "float3 bd_rcp(float3 bd_x){return clamp(1/bd_x,-3.4e38,3.4e38);} "
    "float4 bd_rcp(float4 bd_x){return clamp(1/bd_x,-3.4e38,3.4e38);} ";

// Turns each division "a / b" into "a * bd_rcp(b)" and "a /= b;" into
// "a *= bd_rcp(b);". A divisor that is a plain number is left alone: it cannot
// be zero at run time, and two whole numbers keep their whole-number division.
// For the same reason a divisor that is a variable declared "int" in this
// shader is left alone, as is "a /= b" where a is one: the reciprocal would
// turn a whole-number division into a fractional one.
static bool UseNineDivision(std::string& source)
{
    const std::string plain = WithoutComments(source);
    auto word = [](char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    auto closing = [&](size_t open) -> size_t // the bracket that closes the one at "open"
    {
        int depth = 0;
        for (size_t at = open; at < plain.size(); at++)
        {
            const char c = plain[at];
            if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') { if (--depth == 0) return at; }
            else if (c == ';' || c == '{' || c == '}') break;
        }
        return std::string::npos;
    };
    // The names declared as whole numbers: "int a", "int a = 1, b", a parameter "int a".
    std::vector<std::string> wholeNumbers;
    for (size_t at = 0; at < plain.size();)
    {
        if (!word(plain[at]) || (at > 0 && (word(plain[at - 1]) || plain[at - 1] == '.'))) { at++; continue; }
        size_t end = at;
        while (end < plain.size() && word(plain[end])) end++;
        const std::string type = plain.substr(at, end - at);
        at = end;
        if (type != "int" && type != "uint" && type != "int2" && type != "int3" && type != "int4") continue;
        // One or more names, separated by commas outside any bracket.
        int depth = 0;
        bool expectName = true;
        bool afterName = false; // nothing but blanks since a name
        for (; at < plain.size(); at++)
        {
            const char c = plain[at];
            if (blank(c)) continue;
            // "int f(int a, int b)": the bracket after a name opens a parameter list. Stop
            // here, so that the scan goes through the list and finds its whole numbers.
            if (afterName && depth == 0 && c == '(') break;
            afterName = false;
            if (expectName && depth == 0)
            {
                if (!(isalpha(static_cast<unsigned char>(c)) || c == '_')) break;
                size_t nameEnd = at;
                while (nameEnd < plain.size() && word(plain[nameEnd])) nameEnd++;
                const std::string name = plain.substr(at, nameEnd - at);
                at = nameEnd - 1;
                // A parameter list names the type again: "int a, int b", "int a, inout int b".
                if (name == "int" || name == "uint" || name == "int2" || name == "int3" || name == "int4" ||
                    name == "in" || name == "out" || name == "inout" || name == "const") continue;
                // "int a, float b": what follows is not a whole number.
                if (name.compare(0, 5, "float") == 0 || name.compare(0, 4, "half") == 0 || name.compare(0, 4, "bool") == 0 ||
                    name.compare(0, 6, "double") == 0 || name.compare(0, 7, "sampler") == 0) break;
                wholeNumbers.push_back(name);
                expectName = false;
                afterName = true;
            }
            else if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') { if (--depth < 0) break; }
            else if (c == ',' && depth == 0) expectName = true;
            else if (c == ';' || c == '{' || c == '}') break;
        }
    }
    auto wholeNumber = [&](size_t from, size_t to)
    {
        return std::find(wholeNumbers.begin(), wholeNumbers.end(), plain.substr(from, to - from)) != wholeNumbers.end();
    };
    struct Insert { size_t at; const char* text; };
    std::vector<Insert> inserts;
    std::vector<size_t> slashes;
    for (size_t slash = 0; (slash = plain.find('/', slash)) != std::string::npos; slash++)
    {
        // Not inside a preprocessor line: an #include path, or a macro whose text is pasted elsewhere.
        size_t line = plain.rfind('\n', slash);
        line = line == std::string::npos ? 0 : line + 1;
        while (line < slash && blank(plain[line])) line++;
        if (plain[line] == '#') continue;

        size_t at = slash + 1;
        if (at < plain.size() && plain[at] == '=')
        {
            // "a /= b" with a whole-number a stays a whole-number division.
            size_t leftEnd = slash;
            while (leftEnd > 0 && blank(plain[leftEnd - 1])) leftEnd--;
            size_t leftStart = leftEnd;
            while (leftStart > 0 && word(plain[leftStart - 1])) leftStart--;
            if (leftEnd > leftStart && wholeNumber(leftStart, leftEnd)) continue;
            // "/=": everything up to the end of the statement is the divisor.
            size_t start = at + 1, end = start;
            int depth = 0;
            for (; end < plain.size(); end++)
            {
                const char c = plain[end];
                if (c == '(' || c == '[') depth++;
                else if (c == ')' || c == ']') { if (--depth < 0) break; }
                else if ((c == ';' || c == ',') && depth == 0) break;
                else if (c == '{' || c == '}') { end = plain.size(); break; }
            }
            if (end >= plain.size() || depth != 0 || plain[end] != ';') continue;
            slashes.push_back(slash);
            inserts.push_back({ start, "bd_rcp(" });
            inserts.push_back({ end, ")" });
            continue;
        }
        while (at < plain.size() && blank(plain[at])) at++;
        const size_t start = at;
        while (at < plain.size() && (plain[at] == '-' || plain[at] == '+' || blank(plain[at]))) at++;
        if (at >= plain.size()) continue;
        if (isdigit(static_cast<unsigned char>(plain[at])) || plain[at] == '.') continue; // a plain number
        size_t end;
        // A cast in front, "(float)x": the divisor goes on after it.
        for (;;)
        {
            if (plain[at] != '(') break;
            const size_t close = closing(at);
            if (close == std::string::npos) break;
            bool typeName = close > at + 1;
            for (size_t i = at + 1; i < close && typeName; i++) typeName = word(plain[i]) || blank(plain[i]);
            size_t next = close + 1;
            while (next < plain.size() && blank(plain[next])) next++;
            if (!typeName || next >= plain.size() || !(word(plain[next]) || plain[next] == '(') ||
                isdigit(static_cast<unsigned char>(plain[next]))) break;
            at = next;
        }
        if (plain[at] == '(')
        {
            end = closing(at);
            if (end == std::string::npos) continue;
            end++;
        }
        else if (word(plain[at]))
        {
            end = at;
            while (end < plain.size() && word(plain[end])) end++;
            if (wholeNumber(at, end)) continue;
        }
        else continue;
        // What follows belongs to the divisor too: a call, an index, a member.
        for (;;)
        {
            size_t next = end;
            while (next < plain.size() && blank(plain[next])) next++;
            if (next >= plain.size()) break;
            if (plain[next] == '(' || plain[next] == '[')
            {
                const size_t close = closing(next);
                if (close == std::string::npos) { end = std::string::npos; break; }
                end = close + 1;
            }
            else if (plain[next] == '.' && next + 1 < plain.size() && (isalpha(static_cast<unsigned char>(plain[next + 1])) || plain[next + 1] == '_'))
            {
                end = next + 1;
                while (end < plain.size() && word(plain[end])) end++;
            }
            else break;
        }
        if (end == std::string::npos) continue;
        slashes.push_back(slash);
        inserts.push_back({ start, "bd_rcp(" });
        inserts.push_back({ end, ")" });
    }
    if (slashes.empty()) return false;
    for (size_t slash : slashes) source[slash] = '*';
    // From the last to the first, so that what is inserted never moves a place still to come.
    std::stable_sort(inserts.begin(), inserts.end(), [](const Insert& a, const Insert& b) { return a.at > b.at; });
    for (const Insert& insert : inserts) source.insert(insert.at, insert.text);
    InsertHelpers(source, kNineReciprocal);
    return true;
}

// The first component of a value, whatever its width.
static const char kNineFloat1[] =
    "float bd_f1(float bd_x){return bd_x;} "
    "float bd_f1(float2 bd_x){return bd_x.x;} "
    "float bd_f1(float3 bd_x){return bd_x.x;} "
    "float bd_f1(float4 bd_x){return bd_x.x;} ";

// "float1" as the old Direct3D 9 compiler reads it. There a float1 variable is a
// vector of one, and arithmetic between it and a wider vector keeps only the
// first component: "abs(colour + f)" is one number. The newer compiler treats
// the variable as a plain number and keeps every component. So each run of
// arithmetic that has a float1 variable as one of its terms is wrapped:
// "colour + f" becomes "bd_f1(colour + f)". Where every term is a single number
// already the wrap changes nothing.
static bool UseNineFloat1(std::string& source)
{
    if (source.find("float1") == std::string::npos) return false;
    const std::string plain = WithoutComments(source);
    auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    auto wordAt = [&](size_t at, size_t& end) // the identifier or number starting at "at"
    {
        end = at;
        while (end < plain.size() && IsWord(plain[end])) end++;
        return plain.substr(at, end - at);
    };
    // The names declared float1: "float1 a", "float1 a = 1, b", a parameter "float1 a".
    std::vector<std::string> names;
    for (size_t at = 0; (at = plain.find("float1", at)) != std::string::npos; at += 6)
    {
        if ((at > 0 && (IsWord(plain[at - 1]) || plain[at - 1] == '.')) || (at + 6 < plain.size() && IsWord(plain[at + 6]))) continue;
        int depth = 0;
        bool expectName = true;
        for (size_t i = at + 6; i < plain.size(); i++)
        {
            const char c = plain[i];
            if (blank(c)) continue;
            if (expectName && depth == 0)
            {
                if (!(isalpha(static_cast<unsigned char>(c)) || c == '_')) break;
                size_t end;
                const std::string name = wordAt(i, end);
                size_t next = end;
                while (next < plain.size() && blank(plain[next])) next++;
                if (next < plain.size() && plain[next] == '(') break; // a function that returns float1
                names.push_back(name);
                i = end - 1;
                expectName = false;
            }
            else if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') { if (--depth < 0) break; }
            else if (c == ',' && depth == 0) expectName = true;
            else if (c == ';' || c == '{' || c == '}') break;
        }
    }
    if (names.empty()) return false;
    // A name that is also declared with another type somewhere, or is a macro, is left alone.
    auto previousWord = [&](size_t at)
    {
        while (at > 0 && blank(plain[at - 1])) at--;
        size_t start = at;
        while (start > 0 && IsWord(plain[start - 1])) start--;
        return plain.substr(start, at - start);
    };
    auto isName = [&](const std::string& word) { return std::find(names.begin(), names.end(), word) != names.end(); };
    for (size_t at = 0; at < plain.size();)
    {
        if (!IsWord(plain[at]) || (at > 0 && plain[at - 1] == '.')) { at++; continue; }
        size_t end;
        const std::string word = wordAt(at, end);
        if (isName(word))
        {
            const std::string before = previousWord(at);
            const bool otherType = before != "float1" && (before.compare(0, 5, "float") == 0 || before.compare(0, 3, "int") == 0 ||
                before.compare(0, 4, "uint") == 0 || before.compare(0, 4, "half") == 0 || before.compare(0, 4, "bool") == 0 ||
                before.compare(0, 6, "double") == 0 || before.compare(0, 7, "sampler") == 0 || before == "define");
            if (otherType) names.erase(std::remove(names.begin(), names.end(), word), names.end());
        }
        at = end;
    }
    if (names.empty()) return false;

    struct Span { size_t from, to; };
    std::vector<Span> spans;
    auto stops = [](char c) { return c == ',' || c == ';' || c == '{' || c == '}' || c == '=' || c == '?' || c == ':' || c == '<' || c == '>' || c == '!' || c == '&' || c == '|' || c == '^'; };
    for (size_t at = 0; at < plain.size();)
    {
        if (!IsWord(plain[at]) || (at > 0 && (IsWord(plain[at - 1]) || plain[at - 1] == '.'))) { at++; continue; }
        size_t end;
        const std::string word = wordAt(at, end);
        const size_t start = at;
        at = end;
        if (!isName(word)) continue;
        // Not on a preprocessor line.
        size_t line = plain.rfind('\n', start);
        line = line == std::string::npos ? 0 : line + 1;
        while (line < start && blank(plain[line])) line++;
        if (plain[line] == '#') continue;
        // The variable itself, not a member or an element of it, and not its declaration.
        size_t from = start, to = end;
        size_t next = to;
        while (next < plain.size() && blank(plain[next])) next++;
        if (next < plain.size() && (plain[next] == '.' || plain[next] == '[' || plain[next] == '(')) continue;
        if (previousWord(start) == "float1") continue;
        // "(f)" is still the variable.
        for (;;)
        {
            size_t left = from, right = to;
            while (left > 0 && blank(plain[left - 1])) left--;
            while (right < plain.size() && blank(plain[right])) right++;
            if (left == 0 || plain[left - 1] != '(' || right >= plain.size() || plain[right] != ')') break;
            size_t name = left - 1;
            while (name > 0 && blank(plain[name - 1])) name--;
            if (name > 0 && IsWord(plain[name - 1])) break; // a call or a constructor
            size_t after = right + 1;
            while (after < plain.size() && blank(plain[after])) after++;
            if (after < plain.size() && (plain[after] == '.' || plain[after] == '[')) break;
            from = left - 1;
            to = right + 1;
        }
        // Outwards to the ends of the run of arithmetic it stands in.
        size_t left = from;
        bool good = true;
        for (int leftDepth = 0; left > 0;)
        {
            const char c = plain[left - 1];
            if (c == ')' || c == ']') leftDepth++;
            else if (c == '(' || c == '[') { if (leftDepth == 0) break; leftDepth--; }
            else if (leftDepth == 0 && stops(c)) break;
            else if (leftDepth == 0 && IsWord(c))
            {
                size_t wordStart = left - 1;
                while (wordStart > 0 && IsWord(plain[wordStart - 1])) wordStart--;
                const std::string keyword = plain.substr(wordStart, left - wordStart);
                if (keyword == "return" || keyword == "else" || keyword == "do") break;
                left = wordStart;
                continue;
            }
            left--;
        }
        size_t right = to;
        for (int rightDepth = 0; right < plain.size(); right++)
        {
            const char c = plain[right];
            if (c == '(' || c == '[') rightDepth++;
            else if (c == ')' || c == ']') { if (rightDepth == 0) break; rightDepth--; }
            else if (rightDepth == 0 && stops(c)) break;
        }
        if (right >= plain.size()) continue;
        // "f *= x" and "f = x": the run is what is assigned to, not a value.
        if (plain[right] == '=' && !(right + 1 < plain.size() && plain[right + 1] == '=')) good = false;
        while (left < from && blank(plain[left])) left++;
        while (right > to && blank(plain[right - 1])) right--;
        if (!good || (left == from && right == to)) continue;
        // It needs an operator between two terms, and a term that is not a number or a float1 name.
        bool binary = false, otherTerm = false, hadTerm = false;
        int termDepth = 0;
        for (size_t i = left; i < right; i++)
        {
            const char c = plain[i];
            if (blank(c)) continue;
            if (c == '(' || c == '[') { termDepth++; hadTerm = true; continue; }
            if (c == ')' || c == ']') { termDepth--; continue; }
            if (IsWord(c))
            {
                size_t wordEnd;
                const std::string term = wordAt(i, wordEnd);
                // The sign inside "1e-5" belongs to the number.
                if (isdigit(static_cast<unsigned char>(term[0])) && (term.back() == 'e' || term.back() == 'E') && wordEnd < right && (plain[wordEnd] == '-' || plain[wordEnd] == '+'))
                    wordEnd++;
                if (!isdigit(static_cast<unsigned char>(term[0])) && !isName(term)) otherTerm = true;
                hadTerm = true;
                i = wordEnd - 1;
                continue;
            }
            if (c == '.') { hadTerm = true; continue; }
            if (termDepth == 0 && (c == '+' || c == '-' || c == '*' || c == '/' || c == '%'))
            {
                if (hadTerm) binary = true;
                hadTerm = false;
            }
        }
        if (!binary || !otherTerm) continue;
        bool seen = false;
        for (const Span& span : spans) seen = seen || (span.from == left && span.to == right);
        if (!seen) spans.push_back({ left, right });
    }
    if (spans.empty()) return false;
    // From the last place to the first, so that what is inserted never moves a place still to come.
    struct Insert { size_t at; int order; const char* text; };
    std::vector<Insert> inserts;
    for (const Span& span : spans)
    {
        inserts.push_back({ span.from, 0, "bd_f1(" });
        inserts.push_back({ span.to, 1, ")" });
    }
    // At one place, a closing bracket goes in front of an opening one.
    std::stable_sort(inserts.begin(), inserts.end(), [](const Insert& a, const Insert& b) { return a.at != b.at ? a.at > b.at : a.order < b.order; });
    for (const Insert& insert : inserts) source.insert(insert.at, insert.text);
    InsertHelpers(source, kNineFloat1);
    return true;
}

// 1/sqrt(0) as Direct3D 9 shader code computes it: the largest number rather
// than infinity. normalize() is built on it, so there normalize(0) is 0, where
// Direct3D 11 gives not-a-number.
static const char kNineRootReciprocal[] =
    "float bd_rsq(float bd_x){return min(rsqrt(abs(bd_x)),3.4e38);} "
    "float2 bd_rsq(float2 bd_x){return min(rsqrt(abs(bd_x)),3.4e38);} "
    "float3 bd_rsq(float3 bd_x){return min(rsqrt(abs(bd_x)),3.4e38);} "
    "float4 bd_rsq(float4 bd_x){return min(rsqrt(abs(bd_x)),3.4e38);} "
    "float bd_nrm(float bd_x){return bd_x*min(rsqrt(bd_x*bd_x),3.4e38);} "
    "float2 bd_nrm(float2 bd_x){return bd_x*min(rsqrt(dot(bd_x,bd_x)),3.4e38);} "
    "float3 bd_nrm(float3 bd_x){return bd_x*min(rsqrt(dot(bd_x,bd_x)),3.4e38);} "
    "float4 bd_nrm(float4 bd_x){return bd_x*min(rsqrt(dot(bd_x,bd_x)),3.4e38);} ";

// Turns each call of normalize() and rsqrt() into one of the helpers above.
static bool UseNineRootReciprocal(std::string& source)
{
    static const struct { const char* name; const char* helper; } renames[] = { { "normalize", "bd_nrm" }, { "rsqrt", "bd_rsq" } };
    const std::string plain = WithoutComments(source);
    struct Call { size_t at, length; const char* helper; };
    std::vector<Call> found;
    for (const auto& rename : renames)
    {
        const size_t length = strlen(rename.name);
        for (size_t at = 0; (at = plain.find(rename.name, at)) != std::string::npos; at += length)
        {
            if (at > 0 && (IsWord(plain[at - 1]) || plain[at - 1] == '.')) continue;
            size_t open = at + length;
            while (open < plain.size() && (plain[open] == ' ' || plain[open] == '\t')) open++;
            if (open >= plain.size() || plain[open] != '(') continue;
            // "float3 normalize(" would be a function of the preset's own: leave it alone.
            size_t before = at;
            while (before > 0 && (plain[before - 1] == ' ' || plain[before - 1] == '\t' || plain[before - 1] == '\r' || plain[before - 1] == '\n')) before--;
            size_t start = before;
            while (start > 0 && IsWord(plain[start - 1])) start--;
            const std::string previous = plain.substr(start, before - start);
            if (previous.compare(0, 5, "float") == 0 || previous.compare(0, 4, "half") == 0 || previous.compare(0, 3, "int") == 0 ||
                previous.compare(0, 6, "double") == 0 || previous == "define") continue;
            found.push_back({ at, length, rename.helper });
        }
    }
    if (found.empty()) return false;
    // From the last to the first, so that a change of length never moves a call still to come.
    std::sort(found.begin(), found.end(), [](const Call& a, const Call& b) { return a.at > b.at; });
    for (const Call& call : found) source.replace(call.at, call.length, call.helper);
    InsertHelpers(source, kNineRootReciprocal);
    return true;
}

// atan2(0, 0) is 0 in Direct3D 9 shader code and not-a-number in Direct3D 11, where it
// blackens a ray-marched picture that starts at the camera. Each call "atan2(y, x)"
// becomes "atan2(y, (x)+((abs(x)+abs(y))==0?1e-30:0))": a tiny x, only at that point,
// gives the 0. Written into the call so that it suits numbers and vectors alike.
static bool UseNineAtan2(std::string& source)
{
    bool changed = false;
    std::string plain = WithoutComments(source);
    for (size_t from = plain.size();;)
    {
        const size_t at = from ? plain.rfind("atan2", from - 1) : std::string::npos;
        if (at == std::string::npos) break;
        from = at;
        if (at > 0 && (IsWord(plain[at - 1]) || plain[at - 1] == '.')) continue;
        size_t open = at + 5;
        while (open < plain.size() && (plain[open] == ' ' || plain[open] == '\t')) open++;
        if (open >= plain.size() || plain[open] != '(') continue;
        // "float atan2(" would be a function of the preset's own: leave it alone.
        size_t before = at;
        while (before > 0 && (plain[before - 1] == ' ' || plain[before - 1] == '\t' || plain[before - 1] == '\r' || plain[before - 1] == '\n')) before--;
        if (before > 0 && IsWord(plain[before - 1])) continue;
        size_t comma = std::string::npos, close = std::string::npos;
        int depth = 0;
        for (size_t i = open; i < plain.size(); i++)
        {
            const char c = plain[i];
            if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') { if (--depth == 0) { close = i; break; } }
            else if (c == ',' && depth == 1) { if (comma != std::string::npos) break; comma = i; }
            else if (c == ';' || c == '{' || c == '}') break;
        }
        if (comma == std::string::npos || close == std::string::npos) continue;
        // The copies are taken without comments and line ends, so the line numbers stay.
        std::string y = plain.substr(open + 1, comma - open - 1), x = plain.substr(comma + 1, close - comma - 1);
        for (char& ch : y) if (ch == '\r' || ch == '\n') ch = ' ';
        for (char& ch : x) if (ch == '\r' || ch == '\n') ch = ' ';
        source.insert(close, ")+((abs(" + x + ")+abs(" + y + "))==0?1e-30:0)");
        source.insert(comma + 1, "(");
        plain = WithoutComments(source);
        changed = true;
    }
    return changed;
}

// sin, cos and tan as the Direct3D 9 compiler builds them. It first wraps the angle
// into -pi..pi: y = frac(x * (1 / 2pi) + 0.5) * 2pi - pi. Of one number it then takes
// the real sine and cosine. Of a vector it works out a polynomial in y * y instead
// (the cosine series to the tenth power; the sine through a quarter turn), which is
// up to 0.0001 off. A preset that moves its picture by such a value, frame after
// frame, drifts away from the Direct3D 9 picture without this. A number the angle is
// multiplied or divided by goes into the 1 / 2pi, as that compiler does it, so the
// helpers take that factor as their second argument.
static const char kNineTrig[] =
    "float bd_sin(float bd_x,float bd_k){return sin(frac(bd_x*bd_k+0.5)*6.28318548-3.14159274);} "
    "float bd_cos(float bd_x,float bd_k){return cos(frac(bd_x*bd_k+0.5)*6.28318548-3.14159274);} "
    "float bd_tan(float bd_x,float bd_k){float bd_y=frac(bd_x*bd_k+0.5)*6.28318548-3.14159274;return sin(bd_y)*clamp(1/cos(bd_y),-3.4e38,3.4e38);} "
#define BD_NINE_TRIG(T) \
    #T " bd_pl(" #T " bd_q){return ((((-2.52398507e-007*bd_q+2.47609005e-005)*bd_q-0.00138883968)*bd_q+0.0416666418)*bd_q-0.5)*bd_q+1;} " \
    #T " bd_sin(" #T " bd_x,float bd_k){" #T " bd_y=frac(bd_x*bd_k+0.25)*6.28318548-3.14159274;return bd_pl(bd_y*bd_y);} " \
    #T " bd_cos(" #T " bd_x,float bd_k){" #T " bd_y=frac(bd_x*bd_k+0.5)*6.28318548-3.14159274;return bd_pl(bd_y*bd_y);} " \
    #T " bd_tan(" #T " bd_x,float bd_k){return bd_sin(bd_x,bd_k)*clamp(1/bd_cos(bd_x,bd_k),-3.4e38,3.4e38);} "
    BD_NINE_TRIG(float2) BD_NINE_TRIG(float3) BD_NINE_TRIG(float4);
#undef BD_NINE_TRIG

// Reads a number written out at "at" (digits, a point, an exponent, a final f) and
// returns where it ends, or "at" when there is none.
static size_t NumberEnd(const std::string& text, size_t at, size_t end)
{
    size_t i = at;
    bool digits = false;
    while (i < end && isdigit(static_cast<unsigned char>(text[i]))) { i++; digits = true; }
    if (i < end && text[i] == '.') { i++; while (i < end && isdigit(static_cast<unsigned char>(text[i]))) { i++; digits = true; } }
    if (!digits) return at;
    if (i < end && (text[i] == 'e' || text[i] == 'E'))
    {
        size_t e = i + 1;
        if (e < end && (text[e] == '-' || text[e] == '+')) e++;
        if (e < end && isdigit(static_cast<unsigned char>(text[e]))) { while (e < end && isdigit(static_cast<unsigned char>(text[e]))) e++; i = e; }
    }
    if (i < end && (text[i] == 'f' || text[i] == 'F')) i++;
    if (i < end && IsWord(text[i])) return at; // part of a name or of another kind of number
    return i;
}

// Turns each call of sin(), cos() and tan() into one of the helpers above:
// "sin(a)" becomes "bd_sin(a, 0.159154937)" and "sin(1.33 * a)" becomes
// "bd_sin(a, 0.211676061)". A call of numbers only is left to the compiler.
static bool UseNineTrig(std::string& source)
{
    static const char* const names[] = { "sin", "cos", "tan" };
    auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    std::string plain = WithoutComments(source);
    std::vector<size_t> calls; // where each call's name starts
    for (const char* name : names)
    {
        for (size_t at = 0; (at = plain.find(name, at)) != std::string::npos; at += 3)
        {
            if (at > 0 && (IsWord(plain[at - 1]) || plain[at - 1] == '.')) continue;
            size_t open = at + 3;
            while (open < plain.size() && (plain[open] == ' ' || plain[open] == '\t')) open++;
            if (open >= plain.size() || plain[open] != '(') continue;
            // "float sin(" would be a function of the preset's own: leave it alone.
            size_t before = at;
            while (before > 0 && blank(plain[before - 1])) before--;
            size_t start = before;
            while (start > 0 && IsWord(plain[start - 1])) start--;
            const std::string previous = plain.substr(start, before - start);
            if (previous.compare(0, 5, "float") == 0 || previous.compare(0, 4, "half") == 0 || previous.compare(0, 3, "int") == 0 ||
                previous.compare(0, 6, "double") == 0 || previous == "define") continue;
            calls.push_back(at);
        }
    }
    if (calls.empty()) return false;
    // From the last to the first: a call inside another one's argument is done before it.
    std::sort(calls.begin(), calls.end());
    bool changed = false;
    for (size_t n = calls.size(); n-- > 0;)
    {
        const size_t at = calls[n];
        const size_t open = plain.find('(', at);
        size_t close = std::string::npos;
        bool simple = true; // a product of factors, with nothing added, compared or chosen
        struct Factor { size_t from, to; bool divides; };
        std::vector<Factor> factors;
        size_t from = open + 1;
        bool divides = false;
        int depth = 0;
        for (size_t i = open; i < plain.size(); i++)
        {
            const char c = plain[i];
            if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') { if (--depth == 0) { close = i; break; } }
            else if (c == ';' || c == '{' || c == '}') break;
            else if (depth == 1)
            {
                if (c == '*' || c == '/') { factors.push_back({ from, i, divides }); from = i + 1; divides = c == '/'; }
                else if (c == ',' ) { close = std::string::npos; break; } // not the sin of one value
                else if (c == '+' || c == '-')
                {
                    // A sign in front of a factor, or inside a number such as 1e-5, is not a sum.
                    size_t back = i;
                    while (back > from && blank(plain[back - 1])) back--;
                    const bool leading = back == from;
                    const bool exponent = i > from + 1 && (plain[i - 1] == 'e' || plain[i - 1] == 'E') &&
                        (isdigit(static_cast<unsigned char>(plain[i - 2])) || plain[i - 2] == '.');
                    if (!leading && !exponent) simple = false;
                }
                else if (c == '?' || c == ':' || c == '<' || c == '>' || c == '=' || c == '&' || c == '|' || c == '%' || c == '!' || c == '^') simple = false;
            }
        }
        if (close == std::string::npos) continue;
        factors.push_back({ from, close, divides });

        double factor = 1;
        std::string rest; // the argument without the numbers that went into the factor
        bool numbersOnly = false;
        if (simple)
        {
            bool folded = false, other = false;
            for (const Factor& f : factors)
            {
                size_t a = f.from, b = f.to;
                while (a < b && blank(plain[a])) a++;
                while (b > a && blank(plain[b - 1])) b--;
                bool negative = false;
                size_t digits = a;
                if (digits < b && (plain[digits] == '-' || plain[digits] == '+')) { negative = plain[digits] == '-'; digits++; while (digits < b && blank(plain[digits])) digits++; }
                const size_t numberEnd = NumberEnd(plain, digits, b);
                if (numberEnd == b && numberEnd > digits)
                {
                    const double value = atof(plain.substr(digits, numberEnd - digits).c_str());
                    if (f.divides && value == 0) { simple = false; break; }
                    factor = f.divides ? factor / value : factor * value;
                    if (negative) factor = -factor;
                    folded = true;
                    continue;
                }
                if (a == b || f.divides) { simple = false; break; } // "a / b": left as it is written
                if (negative) { factor = -factor; folded = true; a = digits; }
                if (!rest.empty()) rest += "*";
                rest += plain.substr(a, b - a);
                other = true;
            }
            if (simple && !other) numbersOnly = true;
            if (!simple || !folded) { factor = 1; rest.clear(); }
        }
        if (numbersOnly) continue;
        // The compiler divides by 2pi as a float holds it, and rounds the result to a float.
        static const double kTwoPi = 6.2831854820251465;
        char number[48];
        sprintf_s(number, "%.9g", static_cast<double>(static_cast<float>(factor / kTwoPi)));
        if (rest.empty())
            source.insert(close, std::string(",") + number);
        else
        {
            // Line ends of the old argument are kept, so the line numbers stay.
            for (char& ch : rest) if (ch == '\r' || ch == '\n') ch = ' ';
            std::string ends;
            for (size_t i = open + 1; i < close; i++) if (source[i] == '\n') ends += "\r\n";
            source.replace(open + 1, close - open - 1, rest + "," + number + ends);
        }
        source.insert(at, "bd_");
        plain = WithoutComments(source);
        changed = true;
    }
    if (changed) InsertHelpers(source, kNineTrig);
    return changed;
}

static bool UseNineMath(std::string& source)
{
    // Before the divisions: those put a float1 divisor inside a call, where it would not be found.
    const bool truncated = UseNineFloat1(source);
    const bool divided = UseNineDivision(source);
    const bool rooted = UseNineRootReciprocal(source);
    const bool turned = UseNineAtan2(source);
    static const char* const names[] = { "sqrt", "log", "log2", "log10", "pow", "asin", "acos" };
    auto word = [](char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    std::string plain = WithoutComments(source);
    std::vector<size_t> calls; // the position of each call's opening bracket
    for (const char* name : names)
    {
        const size_t length = strlen(name);
        for (size_t at = 0; (at = plain.find(name, at)) != std::string::npos; at += length)
        {
            if (at > 0 && (word(plain[at - 1]) || plain[at - 1] == '.')) continue;
            size_t open = at + length;
            while (open < plain.size() && (plain[open] == ' ' || plain[open] == '\t')) open++;
            if (open >= plain.size() || plain[open] != '(') continue;
            // "float sqrt(" would be a function of the preset's own: leave it alone.
            size_t before = at;
            while (before > 0 && (plain[before - 1] == ' ' || plain[before - 1] == '\t' || plain[before - 1] == '\r' || plain[before - 1] == '\n')) before--;
            size_t start = before;
            while (start > 0 && word(plain[start - 1])) start--;
            const std::string previous = plain.substr(start, before - start);
            if (previous.compare(0, 5, "float") == 0 || previous.compare(0, 4, "half") == 0 || previous.compare(0, 3, "int") == 0 ||
                previous.compare(0, 6, "double") == 0 || previous == "define") continue;
            calls.push_back(open);
        }
    }
    // From the last to the first, so that what is inserted never moves a call still to come.
    std::sort(calls.begin(), calls.end());
    bool changed = false, arcs = false;
    for (size_t n = calls.size(); n-- > 0;)
    {
        const size_t open = calls[n];
        // The last letter tells the names apart: w is pow, of which only the first
        // argument is wrapped; n and s are asin and acos.
        const size_t nameEnd = plain.find_last_not_of(" \t\r\n", open - 1);
        const bool power = nameEnd != std::string::npos && plain[nameEnd] == 'w';
        size_t end = std::string::npos; // where the wrapped argument ends
        int depth = 0;
        for (size_t at = open; at < plain.size(); at++)
        {
            const char c = plain[at];
            if (c == '(' || c == '[') depth++;
            else if (c == ')' || c == ']') { if (--depth == 0) { if (!power) end = at; break; } }
            else if (c == ',' && depth == 1 && power) { end = at; break; }
            else if (c == ';' || c == '{' || c == '}') break;
        }
        if (end == std::string::npos) continue;
        if (power)
        {
            // pow(x, 3): with a whole number written out as the exponent, the compiler multiplies
            // (the Direct3D 9 one too), and that keeps the sign of x. Only a general power is
            // worked out from the size of x alone.
            size_t from = end + 1, to = from;
            for (int inner = 0; to < plain.size(); to++)
            {
                const char c = plain[to];
                if (c == '(' || c == '[') inner++;
                else if (c == ')' || c == ']') { if (inner-- == 0) break; }
                else if (c == ';' || c == '{' || c == '}') { to = plain.size(); break; }
            }
            if (to < plain.size())
            {
                while (from < to && (plain[from] == ' ' || plain[from] == '\t' || plain[from] == '\r' || plain[from] == '\n')) from++;
                while (to > from && (plain[to - 1] == ' ' || plain[to - 1] == '\t' || plain[to - 1] == '\r' || plain[to - 1] == '\n')) to--;
                size_t digit = from;
                if (digit < to && (plain[digit] == '-' || plain[digit] == '+')) digit++;
                const size_t firstDigit = digit;
                while (digit < to && isdigit(static_cast<unsigned char>(plain[digit]))) digit++;
                bool whole = digit > firstDigit;
                if (whole && digit < to && plain[digit] == '.') { digit++; while (digit < to && plain[digit] == '0') digit++; }
                if (whole && digit < to && (plain[digit] == 'f' || plain[digit] == 'F')) digit++;
                if (whole && digit == to) continue;
            }
        }
        const bool arc = nameEnd != std::string::npos && (plain[nameEnd] == 'n' || plain[nameEnd] == 's');
        if (arc)
        {
            // "asin(" becomes "bd_asin(": the name is the four letters that end at nameEnd.
            source.insert(nameEnd - 3, "bd_"); plain.insert(nameEnd - 3, "bd_");
            arcs = true;
            changed = true;
            continue;
        }
        source.insert(end, ")"); plain.insert(end, ")");
        source.insert(open + 1, "abs("); plain.insert(open + 1, "abs(");
        changed = true;
    }
    if (arcs) InsertHelpers(source, kNineArc);
    // Last, so that no other step looks inside the helpers it puts in.
    const bool waved = UseNineTrig(source);
    return changed || divided || truncated || rooted || turned || waved;
}

// Puts helper functions in front of the shader without adding a line, so the line
// numbers in error messages stay those of the preset. They go at the start of the
// first line that is not a preprocessor line.
static void InsertHelpers(std::string& source, const char* helpers)
{
    size_t at = 0;
    bool continued = false;
    while (at < source.size())
    {
        size_t end = source.find('\n', at);
        if (end == std::string::npos) end = source.size();
        const size_t first = source.find_first_not_of(" \t\r", at);
        const bool directive = continued || (first < end && source[first] == '#');
        if (!directive) break;
        size_t last = end;
        while (last > at && (source[last - 1] == '\r' || source[last - 1] == ' ')) last--;
        continued = last > at && source[last - 1] == '\\';
        at = end < source.size() ? end + 1 : end;
    }
    source.insert(at, helpers);
}

// Counts compiles for the troubleshooting log, and notes each failure there.
static void LogCompileResult(HRESULT hr, LPCSTR profile, LPCSTR function, LPCSTR text, UINT length, DX11Blob** errors)
{
    static volatile LONG good = 0, bad = 0;
    const LONG total = FAILED(hr) ? InterlockedIncrement(&bad) + good : InterlockedIncrement(&good) + bad;
    if (FAILED(hr) && errors && *errors)
    {
        // The first error, without the file position in front of it.
        std::string message(static_cast<const char*>((*errors)->GetBufferPointer()));
        size_t at = message.find("error ");
        if (at == std::string::npos) at = 0;
        const size_t end = message.find('\n', at);
        DX11Log("%s compile failed: %s", profile, message.substr(at, end == std::string::npos ? end : end - at).c_str());
        // With BEATDROP_DX11_DUMP set, the failing source goes there too.
        wchar_t folder[MAX_PATH];
        if (GetEnvironmentVariableW(L"BEATDROP_DX11_DUMP", folder, MAX_PATH))
        {
            wchar_t file[MAX_PATH + 32];
            swprintf_s(file, L"%s\\failed-%04ld.txt", folder, bad);
            FILE* out = nullptr;
            if (_wfopen_s(&out, file, L"wb") == 0 && out)
            {
                fprintf(out, "// %s %s\n// %s\n", profile, function, message.c_str());
                fwrite(text, 1, length ? length : strlen(text), out);
                fclose(out);
            }
        }
    }
    if (total % 100 == 0) DX11Log("shader compiles so far: %ld good, %ld failed", good, bad);
}

bool DX9LegacyActive() { return DX11UsingDirect3D9() && DX9LegacyAvailable(); }

// The legacy Direct3D 9 path: the source goes to D3DX untouched, as the original
// program sent it.
static HRESULT CompileLegacy(LPCSTR text, UINT length, const D3DXMACRO* defines, void* include, LPCSTR function, LPCSTR profile,
    DWORD flags, DX11Blob** code, DX11Blob** errors, DX11ConstantTable** table)
{
    const bool background = (flags & DX11SHADER_BACKGROUND) != 0;
    const bool retry = !(flags & DX11SHADER_NO_LEGACY_RETRY);
    flags &= ~(DX11SHADER_BACKGROUND | DX11SHADER_NO_LEGACY_RETRY);
    if (!length) length = static_cast<UINT>(strlen(text));
    IUnknown* made = nullptr;
    IUnknown* messages = nullptr;
    HRESULT hr = DX9LegacyCompile(text, length, defines, include, function, profile, flags, background, &made, &messages);
    // Without the legacy flag D3DX wants D3DCompiler_43.dll, which may be absent;
    // that fails before any message is written. The legacy compiler is packaged.
    // Not for a caller that left the legacy compiler out on purpose (after it crashed).
    if (retry && (FAILED(hr) || !made) && !messages && !(flags & D3DXSHADER_USE_LEGACY_D3DX9_31_DLL))
    {
        if (made) { made->Release(); made = nullptr; }
        hr = DX9LegacyCompile(text, length, defines, include, function, profile, flags | D3DXSHADER_USE_LEGACY_D3DX9_31_DLL,
            background, &made, &messages);
    }
    // An ID3DXBuffer is not an ID3DBlob (its size is a DWORD), so each result is
    // copied into a block of our own.
    auto copied = [](IUnknown* buffer) -> DX11Blob*
    {
        if (!buffer) return nullptr;
        DX11Blob* blob = nullptr;
        const UINT bytes = DX9LegacyBufferSize(buffer);
        if (SUCCEEDED(DX11CreateBuffer(bytes, &blob)) && bytes) memcpy(blob->GetBufferPointer(), DX9LegacyBufferData(buffer), bytes);
        buffer->Release();
        return blob;
    };
    DX11Blob* report = copied(messages);
    DX11Blob* result = (FAILED(hr) || !made) ? nullptr : copied(made);
    if (!result && made && (FAILED(hr))) made->Release();
    LogCompileResult(result ? S_OK : E_FAIL, profile, function, text, length, &report);
    if (errors) *errors = report;
    else if (report) report->Release();
    if (!result) return FAILED(hr) ? hr : E_FAIL;
    *code = result;
    if (table)
    {
        const HRESULT read = DX11GetShaderConstantTable((*code)->GetBufferPointer(), table);
        if (FAILED(read))
        {
            (*code)->Release();
            *code = nullptr;
            return read;
        }
    }
    return hr;
}

HRESULT DX11CompileShader(LPCSTR text, UINT length, const D3DXMACRO* defines, void* include, LPCSTR function, LPCSTR profile,
    DWORD flags, DX11Blob** code, DX11Blob** errors, DX11ConstantTable** table)
{
    if (code) *code = nullptr;
    if (errors) *errors = nullptr;
    if (table) *table = nullptr;
    if (!text || !function || !profile || !code) return D3DERR_INVALIDCALL;
    if (DX9LegacyActive() && !(flags & DX11SHADER_FAILOVER)) return CompileLegacy(text, length, defines, include, function, profile, flags, code, errors, table);
    flags &= ~(D3DXSHADER_USE_LEGACY_D3DX9_31_DLL | DX11SHADER_BACKGROUND | DX11SHADER_NO_LEGACY_RETRY | DX11SHADER_FAILOVER);
    if (!DX11CompilerPresent()) return D3DERR_NOTAVAILABLE;
    const bool vertex = profile[0] == 'v' || profile[0] == 'V';
    // Presets are written in Direct3D 9 HLSL; this mode keeps tex2D, old
    // semantics and the rest of that dialect working on current shader models.
    UINT compileFlags = D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY;
    if (flags & D3DXSHADER_DEBUG) compileFlags |= D3DCOMPILE_DEBUG;
    if (flags & D3DXSHADER_SKIPOPTIMIZATION) compileFlags |= D3DCOMPILE_SKIP_OPTIMIZATION;
    std::string adjusted(text, length ? length : strlen(text));
    bool changed = FixSelfInitialisers(adjusted);
    if (FixZeroDivisors(adjusted)) changed = true;
    const bool nine = DX11UsingDirect3D9(); // Direct3D 9 joins shader stages by semantic name
    // The small Direct3D 9 shader models count instructions, so every saving matters there.
    if (nine && !(flags & (D3DXSHADER_DEBUG | D3DXSHADER_SKIPOPTIMIZATION))) compileFlags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
    if (vertex && !nine && MovePositionOutputLast(adjusted, function)) changed = true;
    if (changed)
    {
        text = adjusted.data();
        length = static_cast<UINT>(adjusted.size());
    }
    // Words that newer HLSL reserves but Direct3D 9 shaders were free to use as
    // names. Renaming them through the preprocessor leaves the source alone.
    static const char* const reserved[] = { "line", "point", "triangle", "lineadj", "triangleadj", "sample", "precise", "linear",
        "noperspective", "nointerpolation", "snorm", "unorm", "globallycoherent", "groupshared" };
    static const char* const renamed[] = { "line_", "point_", "triangle_", "lineadj_", "triangleadj_", "sample_", "precise_", "linear_",
        "noperspective_", "nointerpolation_", "snorm_", "unorm_", "globallycoherent_", "groupshared_" };
    std::vector<D3D_SHADER_MACRO> macros;
    for (const D3DXMACRO* define = defines; define && define->Name; define++) macros.push_back({ define->Name, define->Definition });
    for (size_t i = 0; i < _countof(reserved); i++) macros.push_back({ reserved[i], renamed[i] });
    // The Direct3D 9 compiler quietly computed "double" as float; the small
    // shader models have no doubles and Direct3D 11 hardware need not have them.
    macros.push_back({ "double", "float" });
    macros.push_back({ "double2", "float2" });
    macros.push_back({ "double3", "float3" });
    macros.push_back({ "double4", "float4" });
    macros.push_back({ nullptr, nullptr });
    HRESULT hr = E_FAIL;
    // One target and one set of options, with the source mended from the error list as far as that goes.
    auto compile = [&](const char* target, UINT compileFlags) {
    if (errors && *errors) { (*errors)->Release(); *errors = nullptr; }
    if (*code) { (*code)->Release(); *code = nullptr; }
    for (int attempt = 0; attempt < 10; attempt++)
    {
        hr = D3DCompile(text, length, nullptr, macros.data(),
            static_cast<ID3DInclude*>(include), function, target, compileFlags, 0, code, errors);
        if (SUCCEEDED(hr) || !errors || !*errors) break;
        // error X3005: 'pow': identifier represents a variable, not a function
        const std::string message(static_cast<const char*>((*errors)->GetBufferPointer()), (*errors)->GetBufferSize());
        // error X4029: infinite loop detected - loop never exits
        // The optimiser wrongly reports this for loops that end through a flag
        // ("if (k < 3) {} else { live = false; }") when it tries to flatten
        // them. Asking it to keep real branches and loops avoids that path.
        if (message.find("error X4029") != std::string::npos && !(compileFlags & D3DCOMPILE_PREFER_FLOW_CONTROL))
        {
            compileFlags |= D3DCOMPILE_PREFER_FLOW_CONTROL;
            (*errors)->Release();
            *errors = nullptr;
            if (*code) { (*code)->Release(); *code = nullptr; }
            continue;
        }
        if (FixFromErrorList(adjusted, message))
        {
            text = adjusted.data();
            length = static_cast<UINT>(adjusted.size());
            (*errors)->Release();
            *errors = nullptr;
            if (*code) { (*code)->Release(); *code = nullptr; }
            continue;
        }
        const size_t at = message.find("error X3005: '");
        const size_t quote = at == std::string::npos ? at : message.find('\'', at + 14);
        if (quote == std::string::npos || message.compare(quote, 44, "': identifier represents a variable, not a fu") != 0) break;
        if (!RenameVariable(adjusted, message.substr(at + 14, quote - at - 14))) break;
        text = adjusted.data();
        length = static_cast<UINT>(adjusted.size());
        (*errors)->Release();
        *errors = nullptr;
        if (*code) { (*code)->Release(); *code = nullptr; }
    }
    };
    // MilkDrop gives 0 for smoothstep(a, a, x) (see kGuardedSmoothstep). On Direct3D 9
    // that case stops the compile and is mended below; on Direct3D 11 it compiles
    // and draws a step instead, so there the guarded version is used from the start.
    const bool guardedEleven = !nine;
    std::string withoutNineMath;
    bool nineMath = false;
    if (guardedEleven)
    {
        InsertHelpers(adjusted, kGuardedSmoothstep);
        macros.insert(macros.end() - 1, D3D_SHADER_MACRO{ "smoothstep", "bd_ss" });
        withoutNineMath = adjusted;
        nineMath = UseNineMath(adjusted);
        text = adjusted.data();
        length = static_cast<UINT>(adjusted.size());
    }
    compile(nine ? profile : DX11ShaderTarget(vertex), compileFlags);
    if (FAILED(hr) && guardedEleven)
    {
        // A shader one of the two additions does not suit is compiled without that
        // one, so that the other is kept: first without the guarded smoothstep,
        // then without the Direct3D 9 arithmetic, then without both.
        const std::vector<D3D_SHADER_MACRO> guardedMacros = macros;
        std::vector<D3D_SHADER_MACRO> plainMacros = macros;
        for (size_t i = 0; i + 1 < plainMacros.size(); i++)
            if (!strcmp(plainMacros[i].Name, "smoothstep")) { plainMacros.erase(plainMacros.begin() + i); break; }
        const std::string withNineMath = adjusted;
        auto attempt = [&](const std::string& source, const std::vector<D3D_SHADER_MACRO>& names, const char* note)
        {
            adjusted = source;
            text = adjusted.data();
            length = static_cast<UINT>(adjusted.size());
            macros = names;
            compile(DX11ShaderTarget(vertex), compileFlags);
            if (SUCCEEDED(hr)) DX11Log("%s left out of one shader", note);
        };
        attempt(withNineMath, plainMacros, "guarded smoothstep");
        if (FAILED(hr) && nineMath) attempt(withoutNineMath, guardedMacros, "Direct3D 9 arithmetic");
        if (FAILED(hr) && nineMath) attempt(withoutNineMath, plainMacros, "guarded smoothstep and Direct3D 9 arithmetic");
    }
    if (FAILED(hr) && nine && !vertex && !(flags & (D3DXSHADER_DEBUG | D3DXSHADER_SKIPOPTIMIZATION)))
    {
        // The Direct3D 9 compiler fitted these presets into the small shader
        // models; the current one is stricter and optimises differently. So a
        // failed shader gets more tries: model 3 instead of 2 where the card
        // has it (more instructions, constants and texture reads), then real
        // branches and loops instead of flattened ones, then no optimiser
        // (which is where internal compiler errors and loop unrolling limits come from).
        const UINT plain = compileFlags & ~static_cast<UINT>(D3DCOMPILE_OPTIMIZATION_LEVEL3);
        const bool model2 = _strnicmp(profile, "ps_2", 4) == 0;
        const char* target = (model2 && g_ninePixelShader3) ? "ps_3_0" : profile;
        const UINT ladder[] = { compileFlags, compileFlags | D3DCOMPILE_PREFER_FLOW_CONTROL, plain | D3DCOMPILE_SKIP_OPTIMIZATION };
        bool guarded = false, guardedPow = false;
        auto guard = [&]() -> bool
        {
            bool mended = false;
            if (!errors || !*errors) return false;
            const std::string message(static_cast<const char*>((*errors)->GetBufferPointer()), (*errors)->GetBufferSize());
            if (message.find("error X4579") == std::string::npos) return false;
            // Zero divisors on the reported lines, in case the pass before compiling missed a form.
            for (size_t at = 0; (at = message.find("): error X4579", at)) != std::string::npos; at += 10)
            {
                const size_t open = message.rfind('(', at);
                UINT line = 0;
                if (open == std::string::npos || sscanf_s(message.c_str() + open, "(%u", &line) != 1 || !line) continue;
                size_t begin = 0;
                for (UINT i = 1; i < line && begin != std::string::npos; i++)
                {
                    begin = adjusted.find('\n', begin);
                    if (begin != std::string::npos) begin++;
                }
                if (begin == std::string::npos) continue;
                size_t end = adjusted.find('\n', begin);
                if (end == std::string::npos) end = adjusted.size();
                std::string row = adjusted.substr(begin, end - begin);
                FixZeroDivisors(row);
                if (row != adjusted.substr(begin, end - begin)) mended = true;
                if (!guardedPow && row.find("pow") != std::string::npos)
                {
                    // Added at the end of this pass, so the line numbers above stay right.
                    guardedPow = mended = true;
                    macros.insert(macros.end() - 1, D3D_SHADER_MACRO{ "pow", "bd_pow" });
                }
                adjusted.replace(begin, end - begin, row);
            }
            if (guardedPow && adjusted.find("bd_pow(float bd_x") == std::string::npos) InsertHelpers(adjusted, kGuardedPow);
            if (!guarded)
            {
                guarded = mended = true;
                InsertHelpers(adjusted, kGuardedSmoothstep);
                macros.insert(macros.end() - 1, D3D_SHADER_MACRO{ "smoothstep", "bd_ss" });
            }
            text = adjusted.data();
            length = static_cast<UINT>(adjusted.size());
            return mended;
        };
        // Each mend may uncover the next such line, so a step is repeated while mending still changes something.
        for (int again = 0; again < 4 && FAILED(hr) && guard(); again++) compile(profile, compileFlags);
        for (size_t step = (target == profile) ? 1 : 0; step < _countof(ladder) && FAILED(hr); step++)
        {
            compile(target, ladder[step]);
            for (int again = 0; again < 4 && FAILED(hr) && guard(); again++) compile(target, ladder[step]);
        }
    }
    LogCompileResult(hr, profile, function, text, length, errors);
    if (FAILED(hr)) return hr;
    if (table)
    {
        const HRESULT reflected = DX11GetShaderConstantTable((*code)->GetBufferPointer(), table);
        if (FAILED(reflected))
        {
            (*code)->Release();
            *code = nullptr;
            return reflected;
        }
    }
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Constant tables
// ---------------------------------------------------------------------------
HRESULT DX11ConstantTable::GetDesc(D3DXCONSTANTTABLE_DESC* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    desc->Creator = "BeatDrop Direct3D 11";
    desc->Version = 0;
    desc->Constants = static_cast<UINT>(m_info.params.size());
    return D3D_OK;
}
D3DXHANDLE DX11ConstantTable::GetConstant(D3DXHANDLE parent, UINT index)
{
    return (!parent && index < m_info.params.size()) ? &m_info.params[index] : nullptr;
}
D3DXHANDLE DX11ConstantTable::GetConstantByName(D3DXHANDLE parent, LPCSTR name)
{
    if (parent || !name) return nullptr;
    for (const DX11ShaderParam& param : m_info.params)
        if (param.name == name) return &param;
    return nullptr;
}
HRESULT DX11ConstantTable::GetConstantDesc(D3DXHANDLE constant, D3DXCONSTANT_DESC* desc, UINT* count)
{
    if (!constant || !desc) return D3DERR_INVALIDCALL;
    desc->Name = constant->name.c_str();
    desc->RegisterSet = constant->set;
    desc->RegisterIndex = constant->set == D3DXRS_SAMPLER ? constant->samplerSlot : constant->offset / 16;
    desc->RegisterCount = constant->set == D3DXRS_SAMPLER ? 1 : (constant->bytes + 15) / 16;
    desc->Class = constant->cls;
    desc->Rows = constant->rows;
    desc->Columns = constant->columns;
    desc->Elements = constant->elements;
    desc->Bytes = constant->bytes;
    if (count) *count = 1;
    return D3D_OK;
}
HRESULT DX11ConstantTable::SetVector(DX11Device* device, D3DXHANDLE constant, const DX11Vector4* value)
{
    if (!device || !constant || !value || constant->set == D3DXRS_SAMPLER) return D3DERR_INVALIDCALL;
    device->SetConstantBytes(m_info.vertex, constant->offset, value, min(constant->bytes, 16u));
    return D3D_OK;
}
HRESULT DX11ConstantTable::SetFloat(DX11Device* device, D3DXHANDLE constant, float value)
{
    if (!device || !constant || constant->set == D3DXRS_SAMPLER) return D3DERR_INVALIDCALL;
    device->SetConstantBytes(m_info.vertex, constant->offset, &value, min(constant->bytes, 4u));
    return D3D_OK;
}
HRESULT DX11ConstantTable::SetMatrix(DX11Device* device, D3DXHANDLE constant, const DX11Matrix* value)
{
    if (!device || !constant || !value || constant->set == D3DXRS_SAMPLER) return D3DERR_INVALIDCALL;
    // The matrix arrives in row order. A column-packed shader matrix stores
    // one column per 16-byte register, a row-packed one stores one row.
    float packed[16] = {};
    const UINT rows = min(constant->rows, 4u), columns = min(constant->columns, 4u);
    UINT registers = 0;
    if (constant->cls == D3DXPC_MATRIX_ROWS)
    {
        for (UINT r = 0; r < rows; r++) for (UINT c = 0; c < columns; c++) packed[r * 4 + c] = value->m[r][c];
        registers = rows;
    }
    else
    {
        for (UINT c = 0; c < columns; c++) for (UINT r = 0; r < rows; r++) packed[c * 4 + r] = value->m[r][c];
        registers = columns;
    }
    device->SetConstantBytes(m_info.vertex, constant->offset, packed, min(constant->bytes, registers * 16));
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Shader objects
// ---------------------------------------------------------------------------
static HRESULT CreateConstants(ID3D11Device* device, const DX11ShaderInfo& info, ID3D11Buffer** buffer)
{
    if (!info.bufferBytes) return S_OK;
    if (info.bufferBytes > DX11_CONST_BYTES)
    {
        DX11Log("shader constants need %u bytes; %u are available", info.bufferBytes, static_cast<UINT>(DX11_CONST_BYTES));
        return D3DERR_INVALIDCALL;
    }
    const D3D11_BUFFER_DESC desc = { info.bufferBytes, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    return device->CreateBuffer(&desc, nullptr, buffer);
}

HRESULT DX11Device::CreatePixelShader(const DWORD* code, DX11PixelShader** shader)
{
    if (!shader) return D3DERR_INVALIDCALL;
    *shader = nullptr;
    const SIZE_T bytes = DX11BytecodeSize(code);
    if (!bytes) return D3DERR_INVALIDCALL; // not Direct3D 11 bytecode, such as a stale cache entry
    DX11Lock lock(m_impl);
    ComPtr<ID3D11PixelShader> created;
    HRESULT hr = m_impl->device->CreatePixelShader(code, bytes, nullptr, &created);
    if (FAILED(hr)) return hr;
    DX11PixelShader* result = new DX11PixelShader();
    result->m_shader = created;
    result->m_linkId = m_impl->nextId++;
    hr = DX11Reflect(code, bytes, result->m_info);
    if (SUCCEEDED(hr)) hr = CreateConstants(m_impl->device.Get(), result->m_info, &result->m_constants);
    if (FAILED(hr))
    {
        result->Release();
        return hr;
    }
    *shader = result;
    return D3D_OK;
}

HRESULT DX11Device::CreateVertexShader(const DWORD* code, DX11VertexShader** shader)
{
    if (!shader) return D3DERR_INVALIDCALL;
    *shader = nullptr;
    const SIZE_T bytes = DX11BytecodeSize(code);
    if (!bytes) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    ComPtr<ID3D11VertexShader> created;
    HRESULT hr = m_impl->device->CreateVertexShader(code, bytes, nullptr, &created);
    if (FAILED(hr)) return hr;
    DX11VertexShader* result = new DX11VertexShader();
    result->m_shader = created;
    result->m_id = m_impl->nextId++;
    hr = DX11CompilerPresent() ? D3DCreateBlob(bytes, &result->m_code) : D3DERR_NOTAVAILABLE;
    if (SUCCEEDED(hr))
    {
        memcpy(result->m_code->GetBufferPointer(), code, bytes);
        hr = DX11Reflect(code, bytes, result->m_info);
    }
    if (SUCCEEDED(hr)) hr = CreateConstants(m_impl->device.Get(), result->m_info, &result->m_constants);
    if (FAILED(hr))
    {
        result->Release();
        return hr;
    }
    *shader = result;
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Vertex formats
// ---------------------------------------------------------------------------
static void FinishLayout(DX11Layout& layout)
{
    for (const auto& element : layout.elements)
    {
        if (!strcmp(element.semantic, "COLOR") && element.index == 0) layout.diffuse = true;
        if (!strcmp(element.semantic, "TEXCOORD") && element.index < 8) layout.texMask |= 1u << element.index;
    }
}

HRESULT DX11Device::CreateVertexDeclaration(const D3DVERTEXELEMENT9* elements, DX11VertexDeclaration** declaration)
{
    if (!elements || !declaration) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    DX11VertexDeclaration* result = new DX11VertexDeclaration();
    result->m_id = m_impl->nextId++;
    DX11Layout layout;
    layout.id = result->m_id;
    for (const D3DVERTEXELEMENT9* e = elements; e->Stream != 0xFF; e++)
    {
        result->m_elements.push_back(*e);
        DX11Layout::Element element = { nullptr, e->UsageIndex, DXGI_FORMAT_UNKNOWN, e->Offset };
        switch (e->Type)
        {
        case D3DDECLTYPE_FLOAT1: element.format = DXGI_FORMAT_R32_FLOAT; break;
        case D3DDECLTYPE_FLOAT2: element.format = DXGI_FORMAT_R32G32_FLOAT; break;
        case D3DDECLTYPE_FLOAT3: element.format = DXGI_FORMAT_R32G32B32_FLOAT; break;
        case D3DDECLTYPE_FLOAT4: element.format = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
        case D3DDECLTYPE_D3DCOLOR: element.format = DXGI_FORMAT_B8G8R8A8_UNORM; break;
        default: continue;
        }
        switch (e->Usage)
        {
        case D3DDECLUSAGE_POSITION: element.semantic = "POSITION"; break;
        case 9 /* pre-transformed position */: element.semantic = "POSITION"; layout.rhw = true; break;
        case D3DDECLUSAGE_TEXCOORD: element.semantic = "TEXCOORD"; break;
        case D3DDECLUSAGE_COLOR: element.semantic = "COLOR"; break;
        default: continue;
        }
        layout.elements.push_back(element);
    }
    FinishLayout(layout);
    m_impl->declLayouts[layout.id] = layout;
    *declaration = result;
    return D3D_OK;
}

const DX11Layout* DX11DeviceImpl::CurrentLayout()
{
    if (state.decl)
    {
        auto found = declLayouts.find(state.decl->m_id);
        return found != declLayouts.end() ? &found->second : nullptr;
    }
    const DWORD fvf = state.fvf;
    if (!fvf) return nullptr;
    auto found = fvfLayouts.find(fvf);
    if (found != fvfLayouts.end()) return &found->second;

    DX11Layout layout;
    layout.id = nextId++;
    UINT offset = 0;
    if (fvf & D3DFVF_XYZRHW)
    {
        layout.elements.push_back({ "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, offset });
        layout.rhw = true;
        offset += 16;
    }
    else if (fvf & D3DFVF_XYZ)
    {
        layout.elements.push_back({ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, offset });
        offset += 12;
    }
    else return nullptr;
    if (fvf & 0x010) offset += 12; // normal: lighting is never on
    if (fvf & 0x020) offset += 4;  // per-vertex point size
    if (fvf & D3DFVF_DIFFUSE) { layout.elements.push_back({ "COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, offset }); offset += 4; }
    if (fvf & 0x080) { layout.elements.push_back({ "COLOR", 1, DXGI_FORMAT_B8G8R8A8_UNORM, offset }); offset += 4; }
    const UINT coords = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    for (UINT i = 0; i < coords && i < 8; i++)
    {
        static const DXGI_FORMAT formats[4] = { DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32_FLOAT };
        static const UINT sizes[4] = { 8, 12, 16, 4 };
        const UINT code = (fvf >> (16 + i * 2)) & 3;
        layout.elements.push_back({ "TEXCOORD", i, formats[code], offset });
        offset += sizes[code];
    }
    FinishLayout(layout);
    return &(fvfLayouts[fvf] = layout);
}

ID3D11InputLayout* DX11DeviceImpl::InputLayout(const DX11Layout& layout, UINT shaderId, ID3DBlob* code)
{
    const UINT64 key = (static_cast<UINT64>(layout.id) << 32) | shaderId;
    auto found = inputLayouts.find(key);
    if (found != inputLayouts.end()) return found->second.Get();
    std::vector<D3D11_INPUT_ELEMENT_DESC> elements;
    for (const auto& e : layout.elements)
        elements.push_back({ e.semantic, e.index, e.format, 0, e.offset, D3D11_INPUT_PER_VERTEX_DATA, 0 });
    ComPtr<ID3D11InputLayout> created;
    const HRESULT hr = code ? device->CreateInputLayout(elements.data(), static_cast<UINT>(elements.size()),
        code->GetBufferPointer(), code->GetBufferSize(), &created) : E_FAIL;
    if (FAILED(hr)) DX11Log("vertex format does not fit the vertex shader (0x%08X)", hr);
    inputLayouts[key] = created; // failures are remembered too, so they are reported once
    return created.Get();
}

// ---------------------------------------------------------------------------
// Linking and generated shaders
// ---------------------------------------------------------------------------
static UINT MaskWidth(BYTE mask)
{
    UINT n = 0;
    for (UINT bit = 0; bit < 4; bit++) if (mask & (1 << bit)) n++;
    return n ? n : 4;
}
static bool IsPosition(const DX11ShaderInfo::Link& link) { return link.system && link.semantic == "SV_POSITION"; }

bool DX11DeviceImpl::LinkCompatible(const DX11VertexShader* vertexShader, const DX11PixelShader* pixelShader)
{
    const UINT64 key = (static_cast<UINT64>(vertexShader->m_id) << 32) | pixelShader->m_linkId;
    auto found = checkedLinks.find(key);
    if (found != checkedLinks.end()) return found->second;
    bool ok = true;
    for (const auto& input : pixelShader->m_info.inputs)
    {
        if (input.system && !IsPosition(input)) continue; // values the rasteriser supplies
        bool matched = false;
        for (const auto& output : vertexShader->m_info.outputs)
        {
            if (output.semantic != input.semantic || output.index != input.index) continue;
            matched = output.reg == input.reg && (output.mask & input.mask) == input.mask;
            break;
        }
        if (!matched)
        {
            ok = false;
            DX11Log("vertex shader output does not line up with pixel shader input %s%u; declare the position output last",
                input.semantic.c_str(), input.index);
        }
    }
    checkedLinks[key] = ok;
    return ok;
}

static std::string Format(const char* format, ...)
{
    char text[512];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, _TRUNCATE, format, args);
    va_end(args);
    return text;
}

static const char* const kFloat[5] = { "", "float", "float2", "float3", "float4" };

// The inputs a fixed-function pixel shader is built on: what a vertex shader
// emits, or the standard set when the vertices come straight from the caller.
static std::vector<DX11ShaderInfo::Link> FixedInputs(const DX11VertexShader* vertexShader)
{
    std::vector<DX11ShaderInfo::Link> inputs;
    if (vertexShader)
    {
        inputs = vertexShader->Info().outputs;
        return inputs;
    }
    inputs.push_back({ "COLOR", 0, 0, 0xF, false });
    for (UINT i = 0; i < DX11_FF_STAGES; i++) inputs.push_back({ "TEXCOORD", i, 0, 0xF, false });
    return inputs;
}

static std::string Argument(DWORD argument)
{
    std::string value;
    switch (argument & 0xF)
    {
    case D3DTA_DIFFUSE: value = "diffuse"; break;
    case D3DTA_CURRENT: value = "cur"; break;
    case D3DTA_TEXTURE: value = "tex"; break;
    default: value = "float4(1,1,1,1)"; break;
    }
    if (argument & 0x10) value = "(1 - " + value + ")";   // complement
    if (argument & 0x20) value = "(" + value + ").aaaa";  // alpha replicate
    return value;
}
static std::string Operation(DWORD op, DWORD arg1, DWORD arg2)
{
    switch (op)
    {
    case D3DTOP_SELECTARG1: return Argument(arg1);
    case D3DTOP_SELECTARG2: return Argument(arg2);
    case D3DTOP_MODULATE: return "(" + Argument(arg1) + " * " + Argument(arg2) + ")";
    default: return "cur";
    }
}

DX11PixelShader* DX11DeviceImpl::FixedFunctionPixelShader(const DX11VertexShader* vertexShader, bool flat)
{
    // The texture stages, reduced to what changes the generated code.
    struct Stage { DWORD colorOp, colorArg1, colorArg2, alphaOp, alphaArg1, alphaArg2, coords; bool bound; };
    Stage stages[DX11_FF_STAGES];
    UINT count = 0;
    std::string key = Format("%u|%d", vertexShader ? vertexShader->m_id : 0, flat ? 1 : 0);
    for (; count < DX11_FF_STAGES; count++)
    {
        const DWORD* t = state.tss[count];
        if (t[D3DTSS_COLOROP] == D3DTOP_DISABLE || t[D3DTSS_COLOROP] == 0) break;
        Stage& s = stages[count];
        s = { t[D3DTSS_COLOROP], t[D3DTSS_COLORARG1], t[D3DTSS_COLORARG2], t[D3DTSS_ALPHAOP], t[D3DTSS_ALPHAARG1],
            t[D3DTSS_ALPHAARG2], t[D3DTSS_TEXCOORDINDEX] & 0xF, state.tex[count] != nullptr };
        key += Format("|%u,%u,%u,%u,%u,%u,%u,%d", s.colorOp, s.colorArg1, s.colorArg2, s.alphaOp, s.alphaArg1, s.alphaArg2, s.coords, s.bound ? 1 : 0);
    }
    auto found = generatedPS.find(key);
    if (found != generatedPS.end()) return found->second;

    const std::vector<DX11ShaderInfo::Link> inputs = FixedInputs(vertexShader);
    std::string source;
    for (UINT i = 0; i < count; i++)
        source += Format("Texture2D t%u : register(t%u); SamplerState s%u : register(s%u);\n", i, i, i, i);
    source += "float4 main(";
    std::string diffuse = "float4(1,1,1,1)";
    std::string coords[8];
    for (auto& c : coords) c = "float2(0,0)";
    for (size_t i = 0; i < inputs.size(); i++)
    {
        const auto& in = inputs[i];
        const UINT width = MaskWidth(in.mask);
        const bool position = IsPosition(in);
        const bool color = in.semantic == "COLOR";
        source += Format("%s%s%s v%u : %s%s", i ? ", " : "", (flat && color) ? "nointerpolation " : "", kFloat[position ? 4 : width],
            static_cast<UINT>(i), position ? "SV_Position" : in.semantic.c_str(), position ? "" : Format("%u", in.index).c_str());
        const std::string name = Format("v%u", static_cast<UINT>(i));
        if (color && in.index == 0)
            diffuse = width == 4 ? name : width == 3 ? "float4(" + name + ",1)" : "float4(1,1,1,1)";
        if (in.semantic == "TEXCOORD" && in.index < 8)
            coords[in.index] = width >= 2 ? name + ".xy" : "float2(" + name + ",0)";
    }
    source += ") : SV_Target\n{\n  float4 diffuse = " + diffuse + ";\n  float4 cur = diffuse;\n  float4 tex;\n  float4 next;\n";
    for (UINT i = 0; i < count; i++)
    {
        const Stage& s = stages[i];
        // Direct3D 9 read an unset texture as opaque white.
        source += s.bound ? Format("  tex = t%u.Sample(s%u, %s);\n", i, i, coords[s.coords & 7].c_str()) : "  tex = float4(1,1,1,1);\n";
        source += "  next.rgb = " + Operation(s.colorOp, s.colorArg1, s.colorArg2) + ".rgb;\n";
        source += "  next.a = " + ((s.alphaOp == D3DTOP_DISABLE || s.alphaOp == 0) ? std::string("cur") : Operation(s.alphaOp, s.alphaArg1, s.alphaArg2)) + ".a;\n";
        source += "  cur = next;\n";
    }
    source += "  return cur;\n}\n";

    ComPtr<ID3DBlob> code;
    DX11PixelShader* shader = nullptr;
    if (SUCCEEDED(DX11CompileInternal(source, "main", "ps_4_0", &code)))
        owner->CreatePixelShader(static_cast<const DWORD*>(code->GetBufferPointer()), &shader);
    if (shader) shader->m_fixedFunction = true;
    generatedPS[key] = shader; // a failure is remembered, so it is reported once
    return shader;
}

DX11GeneratedVS* DX11DeviceImpl::GeneratedVertexShader(const DX11Layout& layout, const DX11PixelShader* pixelShader, bool flat, bool expandPoints)
{
    const auto& inputs = pixelShader->m_info.inputs;
    std::string key = Format("%u|%d%d", layout.id, flat ? 1 : 0, expandPoints ? 1 : 0);
    for (const auto& in : inputs) key += Format("|%s%u,%u,%u", in.semantic.c_str(), in.index, in.reg, static_cast<UINT>(in.mask));
    auto found = generatedVS.find(key);
    if (found != generatedVS.end()) return found->second.shader ? &found->second : nullptr;

    std::string source =
        "cbuffer G : register(b0) { row_major float4x4 wvp; float4 vp; float4 pt; };\n"
        "struct VI { float4 pos : POSITION;";
    if (layout.diffuse) source += " float4 c0 : COLOR0;";
    for (UINT i = 0; i < 8; i++) if (layout.texMask & (1u << i)) source += Format(" float4 t%u : TEXCOORD%u;", i, i);
    if (expandPoints) source += " uint id : SV_VertexID;";
    source += " };\nstruct VO {";
    bool positionDeclared = false;
    std::string body;
    for (size_t i = 0; i < inputs.size(); i++)
    {
        const auto& in = inputs[i];
        if (IsPosition(in))
        {
            source += " float4 hpos : SV_Position;";
            positionDeclared = true;
            continue;
        }
        if (in.system) continue;
        const UINT width = MaskWidth(in.mask);
        const bool color = in.semantic == "COLOR";
        source += Format(" %s%s o%u : %s%u;", (flat && color) ? "nointerpolation " : "", kFloat[width], static_cast<UINT>(i), in.semantic.c_str(), in.index);
        std::string value = "float4(0,0,0,1)";
        if (color) value = in.index == 0 ? (layout.diffuse ? "i.c0" : "float4(1,1,1,1)") : "float4(0,0,0,0)";
        else if (in.semantic == "TEXCOORD" && in.index < 8 && (layout.texMask & (1u << in.index))) value = Format("i.t%u", in.index);
        static const char* const swizzle[5] = { "", ".x", ".xy", ".xyz", "" };
        body += Format("  o.o%u = (%s)%s;\n", static_cast<UINT>(i), value.c_str(), swizzle[width]);
    }
    if (!positionDeclared) source += " float4 hpos : SV_Position;";
    source += " };\nVO main(VI i)\n{\n  VO o;\n  float4 p;\n";
    if (layout.rhw)
        // Already in screen space, with pixel centres on whole numbers.
        source += "  float w = i.pos.w > 0 ? 1.0 / i.pos.w : 1.0;\n"
                  "  p = float4(((i.pos.x - vp.x) * vp.z * 2 - 1) * w, (1 - (i.pos.y - vp.y) * vp.w * 2) * w, i.pos.z * w, w);\n";
    else
        source += "  p = mul(float4(i.pos.xyz, 1), wvp);\n";
    if (expandPoints)
        source += "  static const float2 corners[6] = { float2(-1,-1), float2(1,-1), float2(-1,1), float2(-1,1), float2(1,-1), float2(1,1) };\n"
                  "  p.xy += corners[i.id % 6] * pt.xy * p.w;\n";
    source += "  o.hpos = p;\n" + body + "  return o;\n}\n";

    DX11GeneratedVS generated;
    if (SUCCEEDED(DX11CompileInternal(source, "main", "vs_4_0", &generated.code)) &&
        SUCCEEDED(device->CreateVertexShader(generated.code->GetBufferPointer(), generated.code->GetBufferSize(), nullptr, &generated.shader)))
    {
        generated.id = nextId++;
        // The generated outputs must land on the registers the pixel shader reads.
        DX11ShaderInfo info;
        if (SUCCEEDED(DX11Reflect(generated.code->GetBufferPointer(), generated.code->GetBufferSize(), info)))
            for (const auto& in : inputs)
            {
                if (in.system && !IsPosition(in)) continue;
                bool matched = false;
                for (const auto& out : info.outputs)
                    if (out.semantic == in.semantic && out.index == in.index) { matched = out.reg == in.reg && (out.mask & in.mask) == in.mask; break; }
                if (!matched) DX11Log("generated vertex shader does not line up with pixel input %s%u", in.semantic.c_str(), in.index);
            }
    }
    else generated.shader.Reset();
    DX11GeneratedVS& stored = generatedVS[key] = generated;
    return stored.shader ? &stored : nullptr;
}

void DX11DeviceImpl::ReleaseGenerated()
{
    for (auto& entry : generatedPS) if (entry.second) entry.second->Release();
    generatedPS.clear();
    generatedVS.clear();
    inputLayouts.clear();
}
