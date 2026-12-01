// Gambatte's real GameShark decoder and vblank writer (libgambatte/src/interrupter.cpp, compiled as it is) on the
// code forms the bundled Game Boy list ships: only type 01 reaches memory, and "a;b" runs two codes.
// Build: c++ -I<this directory> -I<libgambatte/src> gb_decode.cpp (the stub supplies Memory).
#include <cassert>
#include <cstdio>
#include <utility>
#include <vector>
#define private public   /* applyVblankCheats is the writer under test */
#include "interrupter.h"
#undef private
#include "stub/gambatte-memory.h"   /* defines MEMORY_H: the real gambatte-memory.h is skipped */

std::vector<std::pair<unsigned, unsigned>> writes;
#include "interrupter.cpp"

static std::vector<std::pair<unsigned, unsigned>> run(const char *code)
{
	unsigned short sp = 0xFFFE, pc = 0x150;
	gambatte::Interrupter in(sp, pc);
	gambatte::Memory memory;
	in.setGameShark(code);
	writes.clear();
	in.applyVblankCheats(0, memory);   /* what the vblank interrupt does with the codes */
	std::vector<std::pair<unsigned, unsigned>> out;
	for (auto &w : writes)
		if (w.first < 0xFFF0) out.push_back(w);   /* not the pushes on the stack */
	return out;
}

int main()
{
	auto w = run("01FF3AC0");
	assert(w.size() == 1 && w[0].first == 0xC03A && w[0].second == 0xFF);   /* value FF to C03A */
	w = run("01630ac0");
	assert(w.size() == 1 && w[0].first == 0xC00A && w[0].second == 0x63);   /* lower case */
	assert(run("91630AC0").empty());                                         /* a bank type: never written */
	assert(run("").empty() && run("0163").empty());                           /* nothing, too short */
	w = run("01630AC0;01640AC1");
	assert(w.size() == 2 && w[1].first == 0xC10A && w[1].second == 0x64);
	puts("Gambatte GameShark decoder vectors PASS");
	return 0;
}
