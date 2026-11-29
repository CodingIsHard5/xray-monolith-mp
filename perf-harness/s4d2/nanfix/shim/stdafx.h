// shim for the host-side unit test: only what ik_object_shift.cpp uses
#pragma once
#include <cmath>
#include <cfloat>
#define EPS_S 0.0000001f
#define EPS 0.0000100f
#define VERIFY(x) ((void)0)
#define _valid(x) (true)
inline float _abs(float x) { return std::fabs(x); }
inline float _sqrt(float x) { return std::sqrt(x); }
inline bool fis_zero(float v, float cmp = EPS_S) { return _abs(v) < cmp; }   // xrCore/_std_extensions.h
template <class T> inline void clamp(T& v, const T& lo, const T& hi) { if (v < lo) v = lo; else if (v > hi) v = hi; }
struct ShimDevice { float fTimeGlobal = 0.f, fTimeDelta = 0.f; };
extern ShimDevice Device;
