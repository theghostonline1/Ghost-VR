/* The part of ATL's atlbase.h OpenComposite uses (CComPtr), for mingw-w64. */
#pragma once
#include <unknwn.h>

template <class T> class CComPtr {
public:
	T *p = nullptr;
	CComPtr() = default;
	CComPtr(decltype(nullptr)) {}
	CComPtr(T *q) : p(q) { if (p) p->AddRef(); }
	CComPtr(const CComPtr &o) : p(o.p) { if (p) p->AddRef(); }
	~CComPtr() { if (p) p->Release(); }
	CComPtr &operator=(T *q) { if (q) q->AddRef(); if (p) p->Release(); p = q; return *this; }
	CComPtr &operator=(const CComPtr &o) { return *this = o.p; }
	operator T *() const { return p; }
	T *operator->() const { return p; }
	T &operator*() const { return *p; }
	T **operator&() { return &p; }
	bool operator!() const { return !p; }
	void Release() { if (p) { T *q = p; p = nullptr; q->Release(); } }
	void Attach(T *q) { if (p) p->Release(); p = q; }
	T *Detach() { T *q = p; p = nullptr; return q; }
	template <class Q> HRESULT QueryInterface(Q **out) const { return p->QueryInterface(__uuidof(Q), (void **)out); }
};
