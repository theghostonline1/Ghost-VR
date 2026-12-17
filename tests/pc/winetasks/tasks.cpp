// The task runtime of Visual C++ 2012 (msvcr110/msvcr120), used the way its headers' inline code uses it. Built by
// clang for the MSVC ABI, so classes, vtables, imports and exceptions are the same as a game's. Prints one line per
// check; the same program runs on Microsoft's DLLs and on ours, and the outputs must be equal.
typedef unsigned long DWORD; typedef void *HANDLE;
#ifdef _WIN64
typedef unsigned long long size_t;
#else
typedef unsigned int size_t;
#endif
extern "C" {
__declspec(dllimport) HANDLE __stdcall CreateThread(void*, size_t, DWORD (__stdcall*)(void*), void*, DWORD, DWORD*);
__declspec(dllimport) DWORD __stdcall WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) HANDLE __stdcall CreateEventA(void*, int, int, const char*);
__declspec(dllimport) int __stdcall SetEvent(HANDLE);
__declspec(dllimport) int __stdcall ResetEvent(HANDLE);
__declspec(dllimport) int __stdcall CloseHandle(HANDLE);
__declspec(dllimport) void __stdcall Sleep(DWORD);
__declspec(dllimport) DWORD __stdcall GetCurrentThreadId();
__declspec(dllimport) DWORD __stdcall GetTickCount();
__declspec(dllimport) void __stdcall ExitProcess(unsigned);
__declspec(dllimport) HANDLE __stdcall GetStdHandle(DWORD);
__declspec(dllimport) int __stdcall WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
__declspec(dllimport) const char *__stdcall GetCommandLineA();
__declspec(dllimport) int _vsnprintf(char*, size_t, const char*, __builtin_va_list);
long _InterlockedIncrement(long volatile*); long _InterlockedDecrement(long volatile*);
long _InterlockedExchangeAdd(long volatile*, long); long _InterlockedCompareExchange(long volatile*, long, long);
}
#pragma intrinsic(_InterlockedIncrement,_InterlockedDecrement,_InterlockedExchangeAdd,_InterlockedCompareExchange)
static void say(const char *f, ...) {
    char b[512]; __builtin_va_list a; __builtin_va_start(a,f); int n=_vsnprintf(b,sizeof b,f,a); __builtin_va_end(a);
    DWORD w; WriteFile(GetStdHandle((DWORD)-11),b,n,&w,0);
}
namespace std { class __declspec(dllimport) exception { public: exception(); exception(const exception&); virtual ~exception(); virtual const char *what() const;
    private: const char *_M; bool _D; }; }
void *__cdecl operator new(size_t); void __cdecl operator delete(void*);
#pragma pack(push, 8)
namespace Concurrency {
__declspec(dllimport) void *__cdecl Alloc(size_t); __declspec(dllimport) void __cdecl Free(void*);
class location;
class __declspec(dllimport) event { public: static const unsigned timeout_infinite=(unsigned)-1; event(); ~event(); size_t wait(unsigned=timeout_infinite); void set(); void reset();
    private: void *_chain, *_state; void *_cs[sizeof(void*)==8?7:8]; };
class missing_wait : public std::exception { public: __declspec(dllimport) explicit missing_wait(const char*) throw(); __declspec(dllimport) missing_wait() throw(); };
class invalid_multiple_scheduling : public std::exception { public: __declspec(dllimport) explicit invalid_multiple_scheduling(const char*) throw(); __declspec(dllimport) invalid_multiple_scheduling() throw(); };
#ifndef CRT140
class task_canceled : public std::exception { public: __declspec(dllimport) explicit task_canceled(const char*) throw(); __declspec(dllimport) task_canceled() throw(); };
class invalid_operation : public std::exception { public: __declspec(dllimport) explicit invalid_operation(const char*) throw(); __declspec(dllimport) invalid_operation() throw(); };
#endif
class operation_timed_out : public std::exception { public: __declspec(dllimport) explicit operation_timed_out(const char*) throw(); __declspec(dllimport) operation_timed_out() throw(); };
__declspec(dllimport) unsigned int __cdecl GetProcessorCount();
class __declspec(dllimport) Context { public: static bool __cdecl IsCurrentTaskCollectionCanceling(); static unsigned int __cdecl Id(); };
namespace details {
class _Interruption_exception : public std::exception { public: __declspec(dllimport) explicit _Interruption_exception(const char*) throw(); __declspec(dllimport) _Interruption_exception() throw(); };
typedef void (__cdecl *TaskProc)(void*);
class _RefCounterBase { public: virtual ~_RefCounterBase() {}
    long _Reference() { return _InterlockedIncrement(&_M_refCount); }
    long _Release() { long r=_InterlockedDecrement(&_M_refCount); if (!r) _Destroy(); return r; }
    long refs() const { return _M_refCount; }
  protected: virtual void _Destroy() { delete this; }
    _RefCounterBase(long i=1) : _M_refCount(i) {}
    volatile long _M_refCount; };
class _CancellationTokenState;
class _CancellationTokenRegistration : public _RefCounterBase {
  public: _CancellationTokenRegistration(long i=1) : _RefCounterBase(i), _M_state(3), _M_pTokenState(0) {}
    _CancellationTokenState *_GetToken() { return _M_pTokenState; }
    long state() { return _M_state; }
  protected: virtual ~_CancellationTokenRegistration() {} virtual void _Exec()=0;
  private: __declspec(dllimport) void _Invoke(); volatile long _M_state; event *_M_pSyncBlock; _CancellationTokenState *_M_pTokenState; void *_M_listEntry[2]; };
class _CancellationTokenState : public _RefCounterBase {
  public: static _CancellationTokenState *_None() { return reinterpret_cast<_CancellationTokenState*>(2); }
    static __declspec(dllimport) _CancellationTokenState *__cdecl _NewTokenState();
    __declspec(dllimport) ~_CancellationTokenState();
    bool _IsCanceled() { return _M_stateFlag!=0; }
    __declspec(dllimport) void _Cancel();
    __declspec(dllimport) _CancellationTokenRegistration *_RegisterCallback(TaskProc, void*, int=1);
    __declspec(dllimport) void _RegisterCallback(_CancellationTokenRegistration*);
    __declspec(dllimport) void _DeregisterCallback(_CancellationTokenRegistration*);
  private: __declspec(dllimport) _CancellationTokenState(); __declspec(dllimport) virtual void _Destroy();
    volatile long _M_stateFlag; event _M_cancelComplete; void *_M_registrations[sizeof(void*)==8?4:5]; };
class _TaskCollectionBase;
struct _Chore { protected: explicit _Chore(TaskProc p) : m_pFunction(p) {} _Chore() {} virtual ~_Chore() {} public: TaskProc m_pFunction; };
class _AllocBase { public: void *operator new(size_t n) { return Alloc(n); } void operator delete(void *p) { Free(p); } };
enum _TaskCollectionStatus { _NotComplete, _Completed, _Canceled };
class _UnrealizedChore : public _Chore, public _AllocBase {
  public: _UnrealizedChore() : _M_pTaskCollection(0) {} virtual ~_UnrealizedChore() {}
    void _SetRuntimeOwnsLifetime(bool v) { _M_fRuntimeOwnsLifetime=v; }
    void check() { _CheckTaskCollection(); }
    void *owner() { return _M_pTaskCollection; }
  protected: template<class T> static void __cdecl _InvokeBridge(T *c) { (*c)(); }
    __declspec(dllimport) void _CheckTaskCollection();
  private: typedef void (__cdecl *CHOREFUNC)(_UnrealizedChore*);
    _TaskCollectionBase *_M_pTaskCollection; CHOREFUNC _M_pChoreFunction; bool _M_fRuntimeOwnsLifetime, _M_fDetached; };
class _TaskCollectionBase { protected: _TaskCollectionBase() {} void *_p; int _d; void *_tok,*_ctx; long _u,_c; void *_e; };
class _TaskCollection : public _TaskCollectionBase {
  public: __declspec(dllimport) _TaskCollection(); __declspec(dllimport) _TaskCollection(_CancellationTokenState*); __declspec(dllimport) ~_TaskCollection() noexcept(false);
    __declspec(dllimport) void _Schedule(_UnrealizedChore*, location*); __declspec(dllimport) void _Schedule(_UnrealizedChore*);
    __declspec(dllimport) void _Cancel(); __declspec(dllimport) bool _IsCanceling();
    __declspec(dllimport) _TaskCollectionStatus __stdcall _RunAndWait(_UnrealizedChore* =0);
  private: void *_M_stealTracker[sizeof(void*)==8?4:5]; long _a, _x, _s; event _ev; void *_o,*_n,*_te; int _ck[2]; volatile long _fl,_ch; DWORD _bq; int _sp; };
class _StackGuard { public: _StackGuard() : _Depth(_GetCurrentInlineDepth()) { ++_Depth; } ~_StackGuard() { --_Depth; }
    bool _ShouldInline(int m) const { return _Depth<=static_cast<size_t>(m); } size_t depth() const { return _Depth; }
  private: size_t &_Depth; __declspec(dllimport) static size_t &__cdecl _GetCurrentInlineDepth(); };
class _AsyncTaskCollection : public _RefCounterBase {
  public: __declspec(dllimport) static _AsyncTaskCollection *__cdecl _NewCollection(_CancellationTokenState*);
    _TaskCollectionStatus _ScheduleWithAutoInline(_UnrealizedChore *c, int mode) { _Reference();
        if (!mode) { _M_taskCollection._Schedule(c); return _NotComplete; }
        _StackGuard g; if (g._ShouldInline(mode)) return _M_taskCollection._RunAndWait(c);
        _M_taskCollection._Schedule(c); return _NotComplete; }
    void _Cancel() { _M_taskCollection._Cancel(); }
    _TaskCollectionStatus _RunAndWait() { _StackGuard g; return _M_taskCollection._RunAndWait(); }
  private: __declspec(dllimport) virtual void _Destroy(); _AsyncTaskCollection(_CancellationTokenState*); _TaskCollection _M_taskCollection; };
class _Beacon_reference { public: volatile long _M_signals; };
class _Cancellation_beacon { public: __declspec(dllimport) _Cancellation_beacon(); __declspec(dllimport) ~_Cancellation_beacon();
    bool _Is_signaled() const { return _M_pRef->_M_signals!=0; } __declspec(dllimport) bool _Confirm_cancel(); private: _Beacon_reference *_M_pRef; };
__declspec(dllimport) void __cdecl _ReportUnobservedException(); __declspec(dllimport) void __cdecl _SetUnobservedExceptionHandler(void (__cdecl*)());
}}
#pragma pack(pop)
using namespace Concurrency; using namespace Concurrency::details;
static volatile long alive, ran, freed;
struct Fn { void (*f)(void*); void *a; };
struct Chore : _UnrealizedChore { Fn fn; volatile long *done;
    Chore(void (*f)(void*), void *a, volatile long *d=0) : done(d) { fn.f=f; fn.a=a; m_pFunction=reinterpret_cast<TaskProc>(&_InvokeBridge<Chore>); _SetRuntimeOwnsLifetime(false); _InterlockedIncrement(&alive); }
    ~Chore() { _InterlockedDecrement(&alive); _InterlockedIncrement(&freed); }
    void operator()() { _InterlockedIncrement(&ran); fn.f(fn.a); } };
static Chore *owned(void (*f)(void*), void *a) { Chore *c=new Chore(f,a); c->_SetRuntimeOwnsLifetime(true); return c; }
static bool settle(volatile long *v, long want) { for (int i=0;i<5000 && *v!=want;i++) Sleep(1); return *v==want; }
struct my_error { int code; };
static volatile long counter;
static void add(void *a) { _InterlockedExchangeAdd(&counter,(long)(size_t)a); }
static void thrower(void *a) { my_error e={(int)(size_t)a}; throw e; }
static void interrupt(void*) { throw _Interruption_exception(); }
static HANDLE gate, started;
static void gated(void*) { SetEvent(started); WaitForSingleObject(gate,(DWORD)-1); _InterlockedIncrement(&counter); }
struct Nest { _TaskCollection *c; int depth; volatile long st; };
static void nested(void *a) { Nest *n=(Nest*)a; if (!n->depth) { _InterlockedIncrement(&counter); return; }
    static volatile long slot; static Nest pool[8192];
    for (int i=0;i<3;i++) { Nest *m=&pool[_InterlockedIncrement(&slot)&8191]; m->c=n->c; m->depth=n->depth-1; n->c->_Schedule(owned(nested,m)); }
    n->c->_RunAndWait(); _InterlockedIncrement(&counter); }
static void nested_nowait(void *a) { Nest *n=(Nest*)a; static volatile long slot; static Nest pool[8192];
    if (n->depth) for (int i=0;i<3;i++) { Nest *m=&pool[_InterlockedIncrement(&slot)&8191]; m->c=n->c; m->depth=n->depth-1; n->c->_Schedule(owned(nested_nowait,m)); }
    _InterlockedIncrement(&counter); }
static void status(const char *n, int s) { say("%s: status %d counter %ld\n",n,s,counter); counter=0; }
static void cb(void *a) { _InterlockedIncrement((volatile long*)a); }
struct MyReg : _CancellationTokenRegistration { volatile long *hits; static volatile long dead; MyReg(volatile long *h) : _CancellationTokenRegistration(1), hits(h) {}
    ~MyReg() { _InterlockedIncrement(&dead); } void _Exec() { _InterlockedIncrement(hits); } };
volatile long MyReg::dead;
struct SelfDereg { _CancellationTokenState *t; _CancellationTokenRegistration *r; volatile long done; };
static void self_dereg(void *a) { SelfDereg *s=(SelfDereg*)a; s->t->_DeregisterCallback(s->r); s->done=1; }
static void slow_cb(void *a) { SetEvent(started); Sleep(150); *(volatile long*)a=1; }
static DWORD __stdcall cancel_thread(void *a) { ((_CancellationTokenState*)a)->_Cancel(); return 0; }
static void canceler(void *a) { ((_TaskCollection*)a)->_Cancel(); counter=Context::IsCurrentTaskCollectionCanceling()*10+((_TaskCollection*)a)->_IsCanceling(); }
static void plain(void*) { counter=Context::IsCurrentTaskCollectionCanceling(); }
static void beacon_chore(void *a) { _Cancellation_beacon b; int before=b._Is_signaled(); SetEvent(started); int i=0; for (;i<4000 && !b._Is_signaled();i++) Sleep(1);
    counter=before*100+(i<4000)*10+b._Confirm_cancel(); }
static DWORD __stdcall waiter(void *a) { ((_AsyncTaskCollection*)a)->_RunAndWait(); _InterlockedIncrement(&counter); return 0; }
static void unobserved() { say("handler called\n"); }

static DWORD __stdcall opener(void*) { WaitForSingleObject(started,(DWORD)-1); Sleep(100); SetEvent(gate); return 0; }
static_assert(sizeof(_TaskCollection)==(sizeof(void*)==8?0xd8:0x88),"_TaskCollection");
static void groups() {
    { _TaskCollection c; status("empty wait",c._RunAndWait()); }
    { _TaskCollection c; for (long i=1;i<=100;i++) c._Schedule(owned(add,(void*)(size_t)i)); status("100 chores",c._RunAndWait()); }
    { _TaskCollection c; Chore h(add,(void*)5); c._Schedule(&h); say("scheduled owner %d\n",h.owner()==&c); int s=c._RunAndWait(); say("owner after %d\n",h.owner()!=0); c._Schedule(&h); c._RunAndWait(); h.check(); status("reused handle",s); }
    { _TaskCollection c; Chore h(add,(void*)7); int s=c._RunAndWait(&h); say("inline owner after %d\n",h.owner()!=0); status("inline chore",s); }
    { _TaskCollection c; c._Schedule(owned(add,(void*)1)); status("schedule, then inline",c._RunAndWait(owned(add,(void*)2))); }
    { ResetEvent(gate); ResetEvent(started); _TaskCollection c; Chore h(gated,0); c._Schedule(&h);
      try { c._Schedule(&h); say("scheduled twice: accepted\n"); } catch (invalid_multiple_scheduling &e) { say("scheduled twice: %s\n",e.what()); }
      SetEvent(gate); status("after twice",c._RunAndWait()); }
    { _TaskCollection c; c._Schedule(owned(thrower,(void*)3)); try { c._RunAndWait(); say("no throw\n"); } catch (my_error &e) { say("caught %d\n",e.code); }
      c._Schedule(owned(add,(void*)1)); status("after exception",c._RunAndWait()); }
    { _TaskCollection c; try { c._RunAndWait(owned(thrower,(void*)4)); say("no throw\n"); } catch (my_error &e) { say("inline caught %d\n",e.code); } status("after inline exception",c._RunAndWait()); }
    { _TaskCollection c; c._Cancel(); say("canceling %d\n",c._IsCanceling()); long r=ran; c._Schedule(owned(add,(void*)1)); int s=c._RunAndWait(); say("ran while canceled %ld\n",ran-r); status("canceled",s); say("canceling after wait %d\n",c._IsCanceling());
      c._Schedule(owned(add,(void*)1)); status("after canceled wait",c._RunAndWait()); }
    { _TaskCollection c; c._Cancel(); long r=ran; int s=c._RunAndWait(owned(add,(void*)1)); say("inline while canceled ran %ld\n",ran-r); status("inline canceled",s); }
    { _TaskCollection c; c._Schedule(owned(canceler,&c)); status("cancel from a chore",c._RunAndWait()); }
    { _TaskCollection c; c._RunAndWait(owned(plain,0)); status("not canceling",1); }
    { _TaskCollection c; ResetEvent(started); c._Schedule(owned(beacon_chore,0)); WaitForSingleObject(started,(DWORD)-1); c._Cancel(); status("beacon",c._RunAndWait()); }
    { bool t=false; try { _TaskCollection c; c._Schedule(owned(add,(void*)1)); Sleep(50); } catch (missing_wait &e) { t=true; say("missing wait: %s\n",e.what()); } say("missing wait thrown %d\n",t); counter=0; }
    { bool t=false; ResetEvent(gate); ResetEvent(started); HANDLE h=CreateThread(0,0,opener,0,0,0); try { _TaskCollection c; c._Schedule(owned(gated,0)); WaitForSingleObject(started,(DWORD)-1); } catch (missing_wait &e) { t=true; say("missing wait: %s\n",e.what()); } say("running at the end: thrown %d counter %ld\n",t,counter); WaitForSingleObject(h,(DWORD)-1); CloseHandle(h); counter=0; }
    { bool t=false; ResetEvent(gate); try { _TaskCollection c; c._Schedule(owned(add,(void*)1)); my_error e={9}; throw e; } catch (my_error &e) { t=true; say("unwound %d\n",e.code); } say("unwound %d\n",t); counter=0; }
    { bool t=false; { _TaskCollection c; Chore *h=new Chore(add,(void*)0); ResetEvent(gate); ResetEvent(started); Chore g(gated,0); c._Schedule(&g); c._Schedule(h);
        WaitForSingleObject(started,(DWORD)-1); say("running owner %d\n",g.owner()!=0); HANDLE o=CreateThread(0,0,opener,0,0,0); try { g.check(); } catch (missing_wait &e) { t=true; say("check: %s\n",e.what()); } WaitForSingleObject(o,(DWORD)-1); CloseHandle(o); say("check counter %ld\n",counter); try { say("wait after check %d\n",c._RunAndWait()); } catch (...) { say("wait threw\n"); } delete h; } say("check threw %d\n",t); counter=0; }
    { _TaskCollection c; c._Schedule(owned(interrupt,0)); int s=-1; try { s=c._RunAndWait(); } catch (_Interruption_exception&) { say("interruption came out\n"); } say("interruption %d\n",s>0); counter=0; }
    { _TaskCollection c; c._Cancel(); c._Cancel(); status("canceled twice",c._RunAndWait()); }
}
// Microsoft's runtime hangs on these: a chore that waits for its own collection
static void nest() {
    { _TaskCollection c; Nest n={&c,5}; c._Schedule(owned(nested,&n)); status("nested waits",c._RunAndWait()); }
    { _TaskCollection c; Nest n={&c,5}; int s=c._RunAndWait(owned(nested,&n)); status("nested inline",s); }
    { _TaskCollection c; Nest n={&c,5}; c._Schedule(owned(nested_nowait,&n)); status("nested without waits",c._RunAndWait()); }
}
static bool own;
#ifdef TOKENS
static void tokens() {
    _CancellationTokenState *t=_CancellationTokenState::_NewTokenState(); volatile long hits=0, hits2=0;
    say("new token refs %ld canceled %d\n",t->refs(),t->_IsCanceled());
    _CancellationTokenRegistration *r=t->_RegisterCallback(cb,(void*)&hits), *r2=t->_RegisterCallback(cb,(void*)&hits2,2);
    say("registration refs %ld %ld state %ld token %d\n",r->refs(),r2->refs(),r->state(),r->_GetToken()==t);
    t->_DeregisterCallback(r2); say("deregistered refs %ld state %ld\n",r2->refs(),r2->state()); r2->_Release(); r2->_Release();
    MyReg *m=new MyReg(&hits2); t->_RegisterCallback(m); say("own registration refs %ld\n",m->refs());
    t->_Cancel(); say("canceled %d hits %ld %ld refs %ld %ld state %ld\n",t->_IsCanceled(),hits,hits2,r->refs(),m->refs(),r->state());
    t->_Cancel(); say("again hits %ld\n",hits); t->_DeregisterCallback(r); r->_Release(); m->_Release(); say("own registration deleted %ld\n",MyReg::dead);
    r=t->_RegisterCallback(cb,(void*)&hits); say("late registration hits %ld refs %ld\n",hits,r->refs()); t->_DeregisterCallback(r); r->_Release();
    { _TaskCollection c(t); long n=ran; c._Schedule(owned(add,(void*)1)); int s=c._RunAndWait(); say("canceled token ran %ld canceling %d\n",ran-n,c._IsCanceling()); status("canceled token",s); }
    say("token refs %ld\n",t->refs()); t->_Release();
    t=_CancellationTokenState::_NewTokenState(); SelfDereg sd={t,0,0}; sd.r=t->_RegisterCallback(self_dereg,&sd); t->_Cancel(); say("deregistered itself %ld refs %ld\n",sd.done,sd.r->refs()); sd.r->_Release(); t->_Release();
    t=_CancellationTokenState::_NewTokenState(); volatile long slow=0; ResetEvent(started); r=t->_RegisterCallback(slow_cb,(void*)&slow); HANDLE h=CreateThread(0,0,cancel_thread,t,0,0); WaitForSingleObject(started,(DWORD)-1); t->_DeregisterCallback(r); say("deregister waited for the callback %ld\n",slow); r->_Release(); WaitForSingleObject(h,(DWORD)-1); CloseHandle(h); t->_Release();
    t=_CancellationTokenState::_NewTokenState(); { _TaskCollection c(t); ResetEvent(started); c._Schedule(owned(beacon_chore,0)); WaitForSingleObject(started,(DWORD)-1); t->_Cancel(); status("beacon by token",c._RunAndWait()); } t->_Release();
    t=_CancellationTokenState::_NewTokenState(); { _TaskCollection c(t); say("token refs with a collection %ld\n",t->refs()); c._Schedule(owned(add,(void*)1)); status("token not canceled",c._RunAndWait()); } say("token refs after %ld\n",t->refs()); t->_Release();
}
#endif
static void async() {
    long f=freed; ResetEvent(gate); ResetEvent(started);
    _AsyncTaskCollection *c=_AsyncTaskCollection::_NewCollection(_CancellationTokenState::_None()); say("async refs %ld\n",c->refs());
    int s=c->_ScheduleWithAutoInline(owned(gated,0),0); WaitForSingleObject(started,(DWORD)-1); say("running refs %ld status %d\n",c->refs(),s);
    HANDLE h[3]; for (int i=0;i<3;i++) h[i]=CreateThread(0,0,waiter,c,0,0); Sleep(50); say("waiting %ld\n",counter); SetEvent(gate); for (int i=0;i<3;i++) { WaitForSingleObject(h[i],(DWORD)-1); CloseHandle(h[i]); }
    say("waiters done %ld freed %ld\n",counter-1,freed-f); counter=0; for (int i=0;i<2000 && c->refs()!=1;i++) Sleep(1); say("idle refs %ld\n",c->refs());
    s=c->_ScheduleWithAutoInline(owned(add,(void*)1),16); say("auto inline refs %ld\n",c->refs()); status("auto inline",s);
    s=c->_ScheduleWithAutoInline(owned(add,(void*)1),-1); status("force inline",s); s=c->_RunAndWait(); status("async wait",s);
    c->_Cancel(); f=freed; long r=ran; s=c->_ScheduleWithAutoInline(owned(add,(void*)1),0); for (int i=0;i<2000 && freed==f;i++) Sleep(1); say("canceled async status %d ran %ld freed %ld\n",s,ran-r,freed-f); s=c->_RunAndWait(); status("canceled async wait",s);
    for (int i=0;i<2000 && c->refs()!=1;i++) Sleep(1); say("refs %ld\n",c->refs()); c->_Release();
    // the last reference goes with the chore
    f=freed; c=_AsyncTaskCollection::_NewCollection(_CancellationTokenState::_None()); c->_ScheduleWithAutoInline(owned(add,(void*)1),0); c->_Release(); settle(&freed,f+1); say("chore outlived its owner %ld\n",freed-f); counter=0;
    { _StackGuard a; { _StackGuard b; say("depth %d inline %d %d %d\n",(int)b.depth(),b._ShouldInline(1),b._ShouldInline(2),b._ShouldInline(-1)); } say("depth %d\n",(int)a.depth()); }
}
static DWORD __stdcall stress_thread(void *a) { unsigned seed=(unsigned)(size_t)a*7919u+1;
    for (int i=0;i<STRESS;i++) { seed=seed*1103515245u+12345u; unsigned k=(seed>>16)%6;
        if (k==0) { _AsyncTaskCollection *c=_AsyncTaskCollection::_NewCollection(_CancellationTokenState::_None()); c->_ScheduleWithAutoInline(owned(add,(void*)1),0); c->_RunAndWait(); c->_Release(); }
        else if (k==1) { _AsyncTaskCollection *c=_AsyncTaskCollection::_NewCollection(0); c->_ScheduleWithAutoInline(owned(add,(void*)1),0); c->_Release(); }
        else if (k==2) { _TaskCollection c; for (int j=0;j<8;j++) c._Schedule(owned(add,(void*)1)); c._RunAndWait(); }
        else if (k==3) { _TaskCollection c; c._Schedule(owned(add,(void*)1)); c._Schedule(owned(thrower,(void*)1)); try { c._RunAndWait(); } catch (my_error&) { _InterlockedIncrement(&counter); } }
        else if (k==4 || !own) { _TaskCollection c; c._Schedule(owned(add,(void*)1)); c._Cancel(); c._RunAndWait(); }
        else { _TaskCollection c; Nest n={&c,2}; c._Schedule(owned(nested,&n)); c._RunAndWait(); } }
    return 0; }
static void stress() { HANDLE h[8]; long a=alive; for (int i=0;i<8;i++) h[i]=CreateThread(0,0,stress_thread,(void*)(size_t)(i+1),0,0);
    for (int i=0;i<8;i++) { if (WaitForSingleObject(h[i],120000)) { say("STRESS STUCK thread %d\n",i); ExitProcess(3); } CloseHandle(h[i]); }
    settle(&alive,a); say("stress left %ld chores\n",alive-a); counter=0; }
extern "C" int mainCRTStartup() {
    gate=CreateEventA(0,1,0,0); started=CreateEventA(0,1,0,0);
    for (const char *c=GetCommandLineA();*c;c++) if (c[0]==' ' && c[1]=='o' && c[2]=='w' && c[3]=='n') own=true;
    if (own) nest();
    groups(); say("chores alive %ld\n",alive);
#ifdef TOKENS
    tokens();
#endif
    async(); say("chores alive %ld\n",alive);
    stress();
    { operation_timed_out e("late"); say("%s\n",e.what()); }
#ifndef CRT140
    { task_canceled e; invalid_operation o("no"); say("[%s] %s\n",e.what()?e.what():"(null)",o.what()); try { throw e; } catch (std::exception &x) { say("as std::exception\n"); } }
    _SetUnobservedExceptionHandler(unobserved); _ReportUnobservedException(); say("after report\n");
#endif
    say("processors %d\n",GetProcessorCount()>0);
    ExitProcess(0); return 0;
}
