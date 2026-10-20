#include <seyrix/libc.h>
#include <seyrix/syscall.h>

namespace {
int global_constructors;

class global_probe {
public:
    global_probe() { ++global_constructors; }
    ~global_probe() { puts("AERO_CPP_GLOBAL_DTOR PASS"); }
};

global_probe global_lifetime;

class base {
public:
    virtual int value() const { return 0; }
    virtual ~base() = default;
};

class derived final : public base {
public:
    explicit derived(int *count):count_(count) { ++*count_; }
    int value() const override { return 40; }
    ~derived() override { --*count_; }
private:
    int *count_;
};

template <typename T>
T add(T left,T right) { return left+right; }

class scoped_resource {
public:
    explicit scoped_resource(int *active):active_(active) { ++*active_; }
    ~scoped_resource() { --*active_; }
    scoped_resource(const scoped_resource &)=delete;
    scoped_resource &operator=(const scoped_resource &)=delete;
private:
    int *active_;
};

int fail(const char *message)
{
    puts(message);
    return 1;
}
}

extern "C" int main(int,char **)
{
    if(global_constructors!=1) { return fail("AERO_CPP_TEST FAIL global constructor"); }
    int active=0;
    {
        scoped_resource resource(&active);
        if(active!=1) { return fail("AERO_CPP_TEST FAIL RAII acquire"); }
    }
    if(active) { return fail("AERO_CPP_TEST FAIL RAII release"); }

    int heap_objects=0;
    base *object=new derived(&heap_objects);
    bool inherited=object->value()==40 && add<int>(3,4)==7 && heap_objects==1;
    delete object;
    if(!inherited || heap_objects) { return fail("AERO_CPP_TEST FAIL inheritance/template/delete"); }

    int64_t pid=seyrix_syscall0(SEYRIX_SYS_GETPID);
    if(pid<=0 || getpid()!=pid) { return fail("AERO_CPP_TEST FAIL C ABI syscall"); }
    puts("AERO_CPP_TEST PASS constructors inheritance templates RAII syscall exit");
    return 0;
}
