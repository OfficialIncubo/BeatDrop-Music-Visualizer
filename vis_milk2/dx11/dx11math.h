/*
  Small row-major, row-vector matrix and vector helpers for the BeatDrop
  Direct3D 11 layer (left-handed, like the rest of the renderer).
*/
#pragma once
#include <math.h>
#include <string.h>

struct DX11Vector3
{
    float x, y, z;
    DX11Vector3() : x(0), y(0), z(0) {}
    DX11Vector3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    DX11Vector3 operator-(const DX11Vector3& o) const { return DX11Vector3(x - o.x, y - o.y, z - o.z); }
    DX11Vector3 operator+(const DX11Vector3& o) const { return DX11Vector3(x + o.x, y + o.y, z + o.z); }
    DX11Vector3 operator*(float s) const { return DX11Vector3(x * s, y * s, z * s); }
};

struct DX11Vector4
{
    float x, y, z, w;
    DX11Vector4() : x(0), y(0), z(0), w(0) {}
    DX11Vector4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    operator float*() { return &x; }
    operator const float*() const { return &x; }
};

struct DX11Matrix
{
    union
    {
        struct { float _11, _12, _13, _14, _21, _22, _23, _24, _31, _32, _33, _34, _41, _42, _43, _44; };
        float m[4][4];
    };
    DX11Matrix() { memset(m, 0, sizeof(m)); }
    operator float*() { return &_11; }
    operator const float*() const { return &_11; }
    DX11Matrix operator*(const DX11Matrix& o) const
    {
        DX11Matrix r;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j] + m[i][3] * o.m[3][j];
        return r;
    }
};

inline DX11Matrix* DX11MatrixIdentity(DX11Matrix* out)
{
    memset(out->m, 0, sizeof(out->m));
    out->_11 = out->_22 = out->_33 = out->_44 = 1.0f;
    return out;
}
// out = a * b; out may be a or b.
inline DX11Matrix* DX11MatrixMultiply(DX11Matrix* out, const DX11Matrix* a, const DX11Matrix* b)
{
    const DX11Matrix r = (*a) * (*b);
    *out = r;
    return out;
}
inline DX11Matrix* DX11MatrixTranslation(DX11Matrix* out, float x, float y, float z)
{
    DX11MatrixIdentity(out);
    out->_41 = x; out->_42 = y; out->_43 = z;
    return out;
}
inline DX11Matrix* DX11MatrixScaling(DX11Matrix* out, float x, float y, float z)
{
    DX11MatrixIdentity(out);
    out->_11 = x; out->_22 = y; out->_33 = z;
    return out;
}
inline DX11Matrix* DX11MatrixRotationX(DX11Matrix* out, float angle)
{
    const float s = sinf(angle), c = cosf(angle);
    DX11MatrixIdentity(out);
    out->_22 = c; out->_23 = s; out->_32 = -s; out->_33 = c;
    return out;
}
inline DX11Matrix* DX11MatrixRotationY(DX11Matrix* out, float angle)
{
    const float s = sinf(angle), c = cosf(angle);
    DX11MatrixIdentity(out);
    out->_11 = c; out->_13 = -s; out->_31 = s; out->_33 = c;
    return out;
}
inline DX11Matrix* DX11MatrixRotationZ(DX11Matrix* out, float angle)
{
    const float s = sinf(angle), c = cosf(angle);
    DX11MatrixIdentity(out);
    out->_11 = c; out->_12 = s; out->_21 = -s; out->_22 = c;
    return out;
}
inline DX11Matrix* DX11MatrixOrthoLH(DX11Matrix* out, float w, float h, float zn, float zf)
{
    DX11MatrixIdentity(out);
    out->_11 = 2.0f / w; out->_22 = 2.0f / h;
    out->_33 = 1.0f / (zf - zn); out->_43 = zn / (zn - zf);
    return out;
}
inline float DX11Dot(const DX11Vector3& a, const DX11Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline DX11Vector3 DX11Cross(const DX11Vector3& a, const DX11Vector3& b)
{
    return DX11Vector3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline DX11Vector3 DX11Normalize(const DX11Vector3& v)
{
    const float len = sqrtf(DX11Dot(v, v));
    return len > 0 ? v * (1.0f / len) : v;
}
inline DX11Matrix* DX11MatrixLookAtLH(DX11Matrix* out, const DX11Vector3* eye, const DX11Vector3* at, const DX11Vector3* up)
{
    const DX11Vector3 z = DX11Normalize(*at - *eye);
    const DX11Vector3 x = DX11Normalize(DX11Cross(*up, z));
    const DX11Vector3 y = DX11Cross(z, x);
    out->_11 = x.x; out->_12 = y.x; out->_13 = z.x; out->_14 = 0;
    out->_21 = x.y; out->_22 = y.y; out->_23 = z.y; out->_24 = 0;
    out->_31 = x.z; out->_32 = y.z; out->_33 = z.z; out->_34 = 0;
    out->_41 = -DX11Dot(x, *eye); out->_42 = -DX11Dot(y, *eye); out->_43 = -DX11Dot(z, *eye); out->_44 = 1;
    return out;
}
