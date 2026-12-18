// A Memory for the cheat decoder test: it only records the writes Interrupter makes.
#ifndef MEMORY_H
#define MEMORY_H
#include <utility>
#include <vector>
extern std::vector<std::pair<unsigned, unsigned>> writes;
namespace gambatte {
class InterruptRequester {
public:
	unsigned pendingIrqs() { return 0; }
	void di() {}
	void ackIrq(unsigned) {}
};
class Memory {
public:
	void write(unsigned address, unsigned data, unsigned long) { writes.emplace_back(address, data); }
};
}
#endif
