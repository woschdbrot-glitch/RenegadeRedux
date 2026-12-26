// Checks wwlib/utf16/unichar.h, the wide text of the web build. Plain C++, so it runs anywhere.
#include "utf16/unichar.h"

#include <cstring>

static int failures = 0;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("FAILED: %s\n", what);
		++failures;
	}
}
#define CHECK(x) check((x), #x)

template<typename... Args>
static std::u16string format(const unichar_t *fmt, Args... args)
{
	unichar_t buffer[256];
	const int len = u_snprintf_u(buffer, 256, fmt, args...);
	CHECK(len == int(u_strlen(buffer)));
	return buffer;
}

int main()
{
	// Text as it is in the game's files: two bytes a character
	const unsigned char file[] = { 'M', 0, 0xFC, 0, 0xAC, 0x20, 0, 0 };
	unichar_t loaded[4];
	memcpy(loaded, file, sizeof(file));
	CHECK(u_strcmp(loaded, u"M\u00FC\u20AC") == 0);

	// Windows meaning of %s and %S, and the forms the game uses
	CHECK(format(u"%s|%S|%hs|%ls", u"wide", "narrow", "h", u"l") == u"wide|narrow|h|l");
	CHECK(format(u"%-5s|%5s|%.2s|%-3S|", u"ab", u"cd", u"xyz", "n") == u"ab   |   cd|xy|n  |");
	CHECK(format(u"%S", "\xC3\xBC") == u"\u00FC");
	CHECK(format(u"%d %02d %.02d %-4d| %u %lu %ld %04x", -5, 7, 3, 12, 4000000000u, 9ul, -9l, 0xBEu) == u"-5 07 03 12  | 4000000000 9 -9 00be");
	CHECK(format(u"%-8.1f|%10.4f|%.2f", 1.25, 2.5, 3.14159) == u"1.2     |    2.5000|3.14");
	CHECK(format(u"%c%c 100%% %*d", u'\u20AC', u'x', 4, 42) == u"\u20ACx 100%   42");
	CHECK(format(u"%I64d %llu", -1ll, 18446744073709551615ull) == u"-1 18446744073709551615");

	// Cut to fit, never past the end
	unichar_t small[5] = { 1, 1, 1, 1, 0x7777 };
	CHECK(u_snprintf_u(small, 4, u"%s", u"abcdef") == 6);
	CHECK(u_strcmp(small, u"abc") == 0 && small[4] == 0x7777);

	// UTF-8 both ways, with the terminator counted
	const char *utf8 = "a\xC3\xBC\xE2\x82\xAC\xF0\x9F\x98\x80";
	unichar_t wide[8];
	char back[16];
	CHECK(u_mbtows(nullptr, utf8, 0) == 6 && u_mbtows(wide, utf8, 8) == 6);
	CHECK(u_strcmp(wide, u"a\u00FC\u20AC\U0001F600") == 0);
	CHECK(u_wstomb(nullptr, wide, 0) == 11 && u_wstomb(back, wide, 16) == 11 && strcmp(back, utf8) == 0);
	CHECK(u_mbtows(wide, "abc", 3) == size_t(-1));
	CHECK(u_mbtows(wide, "\xFF" "a\xC3", 8) == 4 && u_strcmp(wide, u"\uFFFDa\uFFFD") == 0);

	// Searching and comparing
	const unichar_t *text = u"one two one";
	CHECK(u_strstr(text, u"two") == text + 4 && u_strstr(text, u"six") == nullptr);
	CHECK(u_strchr(text, u'o') == text && u_strrchr(text, u'o') == text + 8 && u_strchr(text, 0) == text + 11);
	CHECK(u_strpbrk(text, u" w") == text + 3 && u_strpbrk(text, u"z") == nullptr);
	CHECK(u_strcasecmp(u"\u00DCBER", u"\u00FCber", 0) == 0 && u_strcasecmp(u"a", u"B", 0) < 0);
	CHECK(u_strncasecmp(u"ABx", u"aby", 2, 0) == 0 && u_strncmp(u"abx", u"aby", 3) < 0);
	unichar_t padded[4] = { 9, 9, 9, 9 };
	u_strncpy(padded, u"a", 3);
	CHECK(padded[0] == u'a' && padded[1] == 0 && padded[2] == 0 && padded[3] == 9);

	// Reading numbers
	int number = 0;
	float real = 0;
	unsigned h = 0, m = 0;
	unsigned char red = 0;
	CHECK(u_sscanf_u(u"-42", u"%d", &number) == 1 && number == -42);
	CHECK(u_sscanf_u(u"1.5", u"%f", &real) == 1 && real == 1.5f);
	CHECK(u_sscanf_u(u"3:04", u"%u:%u", &h, &m) == 2 && h == 3 && m == 4);
	CHECK(u_sscanf_u(u"200", u"%hhu", &red) == 1 && red == 200);

	printf(failures == 0 ? "ok\n" : "%d failures\n", failures);
	return failures != 0;
}
