#ifndef EE_TESTS_CLIPBOARD_PAYLOADS_HPP
#define EE_TESTS_CLIPBOARD_PAYLOADS_HPP

#include <cstddef>
#include <string_view>

namespace ClipboardProbe {

constexpr char LargeType[] = "application/x-eepp-clipboard-probe-large";
constexpr char PrimaryText[] = "eepp synthetic primary";
constexpr std::size_t LargeSize = 20 * 1024 * 1024;
constexpr unsigned char LargeByte = 0x5a;

struct Format {
	const char* type;
	std::string_view bytes;
};

constexpr Format Formats[] = {
	{ "text/plain;charset=utf-8", "eepp synthetic clipboard" },
	{ "text/uri-list", "file:///eepp-clipboard-probe/synthetic\r\n" },
	{ "x-special/gnome-copied-files", "cut\nfile:///eepp-clipboard-probe/synthetic" },
	{ "application/x-kde-cutselection", "1" },
};

} // namespace ClipboardProbe

#endif
