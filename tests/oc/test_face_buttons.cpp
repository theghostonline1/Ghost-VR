// OpenComposite patch 0007: a Touch binding written with the other hand's face button letter goes to the button in
// the same place on this hand (right x -> a, right y -> b, left a -> x, left b -> y), the rest stays as it is.
// Budget Cuts 458 lost inventory (right x) and tool select (right y) to "Built invalid input path ... skipping".
#include <cstdio>
#include <cstring>
#include <string>
#include "face_buttons.inc"

int main()
{
	int fails = 0;
	auto expect = [&](const char* in, const char* want) {
		std::string got = SameFaceButtonOnThisHand(in);
		if (got != want) { printf("FAIL %s -> '%s', want '%s'\n", in, got.c_str(), want); fails++; }
	};
	expect("/user/hand/right/input/x/click", "/user/hand/right/input/a/click");
	expect("/user/hand/right/input/y/touch", "/user/hand/right/input/b/touch");
	expect("/user/hand/left/input/a/click", "/user/hand/left/input/x/click");
	expect("/user/hand/left/input/b/click", "/user/hand/left/input/y/click");
	expect("/user/hand/right/input/a/click", "");
	expect("/user/hand/left/input/trigger/value", "");
	printf("test_face_buttons: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
