# GCC 13 compatibility patches for mlibc master (idempotent).
import sys, os
src = sys.argv[1]
def patch(rel, old, new):
    p = os.path.join(src, rel)
    s = open(p).read()
    if new in s:
        return
    assert old in s, f"{rel}: patch context not found"
    open(p, "w").write(s.replace(old, new, 1))
patch("options/internal/include/mlibc/allocator.hpp",
"""	template <typename Self>
	auto &get(this Self &self) {
		if (__atomic_load_n(&self.initialized_, __ATOMIC_ACQUIRE))""",
"""	auto &get() const {
		auto &self = *this;
		if (__atomic_load_n(&self.initialized_, __ATOMIC_ACQUIRE))""")
patch("subprojects/frigg/include/frg/span.hpp",
"""	template <typename Self>
	auto subspan(this Self&& self, size_t disp) {
		FRG_ASSERT(disp <= self.n_);
		return span{self.data() + disp, self.n_ - disp};
	}

	template <typename Self>
	auto subspan(this Self&& self, size_t disp, size_t length) {
		FRG_ASSERT(disp + length <= self.n_);
		return span{self.data() + disp, length};
	}""",
"""	span subspan(size_t disp) const {
		FRG_ASSERT(disp <= n_);
		return span{p_ + disp, n_ - disp};
	}

	span subspan(size_t disp, size_t length) const {
		FRG_ASSERT(disp + length <= n_);
		return span{p_ + disp, length};
	}""")
patch("options/ansi/generic/stdlib.cpp",
"""	auto quick_sort = [&] (this auto self, size_t begin, size_t end) {
		__ensure(begin <= end);
		if (end - begin <= 1)
			return;
		auto pivot = partition(begin, end);
		self(begin, pivot);
		self(pivot + 1, end);
	};

	quick_sort(0, count);""",
"""	auto quick_sort = [&] (auto &self, size_t begin, size_t end) -> void {
		__ensure(begin <= end);
		if (end - begin <= 1)
			return;
		auto pivot = partition(begin, end);
		self(self, begin, pivot);
		self(self, pivot + 1, end);
	};

	quick_sort(quick_sort, 0, count);""")
