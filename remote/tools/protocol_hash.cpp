// Prints the WiVRn protocol hash of the pinned WiVRn source, the value a
// server advertises in its _wivrn._tcp TXT record ("protocol=") and the one a
// client sends in crypto_handshake. Built from WiVRn's own headers, unchanged.
#include "protocol_version.h"
#include <cinttypes>
#include <cstdio>

int main()
{
	std::printf("protocol_revision %d\nprotocol_version %016" PRIx64 "\n", wivrn::protocol_revision, wivrn::protocol_version);
	return 0;
}
