using uint32_t = unsigned int;

#if defined(_WIN32)
#define HOST_EXPORT __declspec(dllexport)
#else
#define HOST_EXPORT
#endif

extern "C" HOST_EXPORT int aero_cpp_cabi_probe(uint32_t value)
{
    return static_cast<int>(value ^ 0x5a5a5a5au);
}

struct LifetimeState { int constructed, destroyed; };

struct Base {
    explicit Base(int value) : number(value) { }
    ~Base() = default;
    virtual int get() const { return number; }
    int number;
};

struct Derived final : Base {
    explicit Derived(int value) : Base(value + 2) { }
    int get() const override { return number * 3; }
};

template <typename T>
static T twice(T value)
{
    return value + value;
}

class ScopedCounter final {
public:
    explicit ScopedCounter(LifetimeState *state) : state_(state)
    {
        ++state_->constructed;
    }
    ~ScopedCounter() { ++state_->destroyed; }
    ScopedCounter(const ScopedCounter &) = delete;
    ScopedCounter &operator=(const ScopedCounter &) = delete;

private:
    LifetimeState *state_;
};

extern "C" HOST_EXPORT int aero_cpp_host_run()
{
    LifetimeState state{0,0};
    int result=0;
    {
        ScopedCounter guard(&state);
        Derived value(4);
        Base *base=&value;
        result=twice(base->get());
    }
    if(state.constructed!=1 || state.destroyed!=1 || result!=36) { return 1; }
    if(aero_cpp_cabi_probe(0x12345678u)!=static_cast<int>(0x12345678u^0x5a5a5a5au)) { return 2; }
    return 0;
}
