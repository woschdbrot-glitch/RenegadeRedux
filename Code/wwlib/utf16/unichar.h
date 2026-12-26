/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 OpenW3D Contributors.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, ors
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#pragma once

#ifndef UNICHAR_H
#define UNICHAR_H

// Wide text for platforms with neither Win32 nor ICU (the web build).
//
// The game's data files and saves store text as UTF-16, two bytes a character (see
// READ_WIDESTRING_CHUNK in chunkio.h). wchar_t is four bytes everywhere but Windows, so it can't be
// used here: two letters from the file would end up in one character. This has the same interface
// as wchar/unichar.h and icu/unichar.h, on top of char16_t.
//
// Formatting follows the Windows wide functions: %s is wide text, %S (or %hs) is narrow text.

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

typedef char16_t unichar_t;
static_assert(sizeof(unichar_t) == 2, "The game's files hold UTF-16 text");

#define U_COMPARE_CODE_POINT_ORDER 0x8000
#define U_CHAR(str) (u##str)

inline size_t u_strlen(const unichar_t *str)
{
	return std::char_traits<unichar_t>::length(str);
}

inline unichar_t *u_strcpy(unichar_t *dst, const unichar_t *src)
{
	std::char_traits<unichar_t>::copy(dst, src, u_strlen(src) + 1);
	return dst;
}

// Like wcsncpy: pads with zeros, and leaves the end off if the text doesn't fit.
inline unichar_t *u_strncpy(unichar_t *dst, const unichar_t *src, size_t count)
{
	size_t i = 0;
	for (; i < count && src[i] != 0; ++i) {
		dst[i] = src[i];
	}
	for (; i < count; ++i) {
		dst[i] = 0;
	}
	return dst;
}

inline unichar_t *u_strcat(unichar_t *dst, const unichar_t *src)
{
	u_strcpy(dst + u_strlen(dst), src);
	return dst;
}

// Upper to lower case for the alphabets of the game's languages (Latin, Greek, Cyrillic). Not
// towlower(): that depends on the C locale.
inline unichar_t u_tolower(unichar_t ch)
{
	if (ch < 0x80) {
		return (ch >= u'A' && ch <= u'Z') ? unichar_t(ch + 32) : ch;
	}
	if ((ch >= 0xC0 && ch <= 0xDE && ch != 0xD7) || (ch >= 0x391 && ch <= 0x3A9 && ch != 0x3A2) || (ch >= 0x410 && ch <= 0x42F)) {
		return unichar_t(ch + 32);
	}
	if (ch >= 0x400 && ch <= 0x40F) {
		return unichar_t(ch + 80);
	}
	if (ch == 0x178) {
		return 0xFF;
	}
	if ((ch >= 0x100 && ch <= 0x12F) || (ch >= 0x132 && ch <= 0x137) || (ch >= 0x14A && ch <= 0x177)) {
		return unichar_t(ch | 1);
	}
	if ((ch >= 0x139 && ch <= 0x148) || (ch >= 0x179 && ch <= 0x17E)) {
		return unichar_t((ch & 1) ? ch + 1 : ch);
	}
	return ch;
}

inline bool u_isspace(unichar_t ch)
{
	return ch == u' ' || (ch >= 0x09 && ch <= 0x0D) || ch == 0x85 || ch == 0xA0 || ch == 0x1680 ||
		(ch >= 0x2000 && ch <= 0x200A) || ch == 0x2028 || ch == 0x2029 || ch == 0x202F || ch == 0x205F || ch == 0x3000;
}

inline int u_strncmp(const unichar_t *a, const unichar_t *b, size_t count)
{
	for (size_t i = 0; i < count; ++i) {
		if (a[i] != b[i]) {
			return a[i] < b[i] ? -1 : 1;
		}
		if (a[i] == 0) {
			break;
		}
	}
	return 0;
}

inline int u_strcmp(const unichar_t *a, const unichar_t *b)
{
	return u_strncmp(a, b, SIZE_MAX);
}

inline int u_strncasecmp(const unichar_t *a, const unichar_t *b, size_t count, uint32_t /* options */)
{
	for (size_t i = 0; i < count; ++i) {
		const unichar_t x = u_tolower(a[i]);
		const unichar_t y = u_tolower(b[i]);
		if (x != y) {
			return x < y ? -1 : 1;
		}
		if (x == 0) {
			break;
		}
	}
	return 0;
}

inline int u_strcasecmp(const unichar_t *a, const unichar_t *b, uint32_t options)
{
	return u_strncasecmp(a, b, SIZE_MAX, options);
}

inline unichar_t *u_strchr(const unichar_t *str, unichar_t ch)
{
	for (;; ++str) {
		if (*str == ch) {
			return const_cast<unichar_t *>(str);
		}
		if (*str == 0) {
			return nullptr;
		}
	}
}

inline unichar_t *u_strrchr(const unichar_t *str, unichar_t ch)
{
	for (size_t i = u_strlen(str) + 1; i-- > 0;) {
		if (str[i] == ch) {
			return const_cast<unichar_t *>(str + i);
		}
	}
	return nullptr;
}

inline unichar_t *u_strstr(const unichar_t *str, const unichar_t *find)
{
	const size_t len = u_strlen(find);
	for (;; ++str) {
		if (u_strncmp(str, find, len) == 0) {
			return const_cast<unichar_t *>(str);
		}
		if (*str == 0) {
			return nullptr;
		}
	}
}

inline unichar_t *u_strpbrk(const unichar_t *str, const unichar_t *accept)
{
	for (; *str != 0; ++str) {
		if (u_strchr(accept, *str) != nullptr) {
			return const_cast<unichar_t *>(str);
		}
	}
	return nullptr;
}

// UTF-8 to UTF-16. As in the other two versions, the result counts the terminator, a null dst only
// measures, and text that doesn't fit returns size_t(-1). Damaged input becomes U+FFFD.
inline size_t u_mbtows(unichar_t *dst, const char *src, size_t len)
{
	const unsigned char *in = reinterpret_cast<const unsigned char *>(src);
	size_t out = 0;
	auto put = [&](uint32_t unit) {
		if (dst != nullptr && out < len) {
			dst[out] = unichar_t(unit);
		}
		++out;
	};

	while (*in != 0) {
		uint32_t code = *in++;
		if (code >= 0x80) {
			const int extra = (code >= 0xC2 && code <= 0xDF) ? 1 : (code >= 0xE0 && code <= 0xEF) ? 2 : (code >= 0xF0 && code <= 0xF4) ? 3 : 0;
			const uint32_t smallest = extra == 1 ? 0x80 : extra == 2 ? 0x800 : 0x10000;
			bool valid = extra != 0;
			code &= 0x3F >> extra;
			for (int i = 0; valid && i < extra; ++i) {
				if ((*in & 0xC0) == 0x80) {
					code = (code << 6) | (*in++ & 0x3F);
				} else {
					valid = false;
				}
			}
			if (!valid || code < smallest || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
				code = 0xFFFD;
			}
		}
		if (code >= 0x10000) {
			put(0xD800 + ((code - 0x10000) >> 10));
			put(0xDC00 + ((code - 0x10000) & 0x3FF));
		} else {
			put(code);
		}
	}
	put(0);

	return (dst != nullptr && out > len) ? size_t(-1) : out;
}

// UTF-16 to UTF-8, same rules as u_mbtows.
inline size_t u_wstomb(char *dst, const unichar_t *src, size_t len)
{
	size_t out = 0;
	auto put = [&](uint32_t byte) {
		if (dst != nullptr && out < len) {
			dst[out] = char(byte);
		}
		++out;
	};

	while (*src != 0) {
		uint32_t code = *src++;
		if (code >= 0xD800 && code <= 0xDBFF && *src >= 0xDC00 && *src <= 0xDFFF) {
			code = 0x10000 + ((code - 0xD800) << 10) + (*src++ - 0xDC00);
		} else if (code >= 0xD800 && code <= 0xDFFF) {
			code = 0xFFFD;
		}
		if (code < 0x80) {
			put(code);
		} else if (code < 0x800) {
			put(0xC0 | (code >> 6));
			put(0x80 | (code & 0x3F));
		} else if (code < 0x10000) {
			put(0xE0 | (code >> 12));
			put(0x80 | ((code >> 6) & 0x3F));
			put(0x80 | (code & 0x3F));
		} else {
			put(0xF0 | (code >> 18));
			put(0x80 | ((code >> 12) & 0x3F));
			put(0x80 | ((code >> 6) & 0x3F));
			put(0x80 | (code & 0x3F));
		}
	}
	put(0);

	return (dst != nullptr && out > len) ? size_t(-1) : out;
}

// Returns the full length without the terminator, like vsnprintf; the text is cut to fit and always
// terminated. Text and characters are handled here, numbers one at a time by snprintf.
inline int u_vsnprintf_u(unichar_t *dst, size_t count, const unichar_t *format, va_list args)
{
	size_t out = 0;
	auto put = [&](unichar_t ch) {
		if (out + 1 < count) {
			dst[out] = ch;
		}
		++out;
	};
	auto put_text = [&](const unichar_t *text, size_t len, int width, bool left) {
		const size_t pad = (width > 0 && size_t(width) > len) ? size_t(width) - len : 0;
		for (size_t i = 0; !left && i < pad; ++i) put(u' ');
		for (size_t i = 0; i < len; ++i) put(text[i]);
		for (size_t i = 0; left && i < pad; ++i) put(u' ');
	};

	while (*format != 0) {
		if (*format != u'%') {
			put(*format++);
			continue;
		}
		++format;
		if (*format == u'%') {
			put(*format++);
			continue;
		}

		std::string flags;
		bool left = false;
		while (*format == u'-' || *format == u'+' || *format == u' ' || *format == u'#' || *format == u'0') {
			left = left || *format == u'-';
			flags += char(*format++);
		}

		auto number = [&]() {
			int value = 0;
			if (*format == u'*') {
				++format;
				return va_arg(args, int);
			}
			while (*format >= u'0' && *format <= u'9' && value < 100000) {
				value = value * 10 + (*format++ - u'0');
			}
			return value;
		};
		int width = number();
		if (width < 0) {
			left = true;
			flags += '-';
			width = -width;
		}
		int precision = -1;
		if (*format == u'.') {
			++format;
			precision = number();
		}

		bool narrow = false;
		bool wide = false;
		int longs = 0;
		bool size = false;
		for (;; ++format) {
			if (*format == u'h') {
				narrow = true;
			} else if (*format == u'l') {
				wide = true;
				++longs;
			} else if (*format == u'w') {
				wide = true;
			} else if (*format == u'z' || *format == u't') {
				size = true;
			} else if (*format == u'j') {
				longs = 2;
			} else if (*format == u'I' && format[1] == u'6' && format[2] == u'4') {
				longs = 2;
				format += 2;
			} else {
				break;
			}
		}

		const unichar_t type = *format;
		if (type == 0) {
			break;
		}
		++format;

		std::string spec = "%" + flags;
		if (width > 0) {
			spec += std::to_string(width);
		}
		if (precision >= 0) {
			spec += "." + std::to_string(precision);
		}
		auto put_number = [&](const char *suffix, auto value) {
			spec += suffix;
			spec += char(type);
			const int len = snprintf(nullptr, 0, spec.c_str(), value);
			if (len > 0) {
				std::string text(size_t(len) + 1, '\0');
				snprintf(text.data(), text.size(), spec.c_str(), value);
				for (int i = 0; i < len; ++i) put(unichar_t((unsigned char)text[size_t(i)]));
			}
		};

		switch (type) {
			case u's':
			case u'S': {
				const size_t limit = precision >= 0 ? size_t(precision) : SIZE_MAX;
				if (narrow || (type == u'S' && !wide)) {
					const char *text = va_arg(args, const char *);
					if (text == nullptr) text = "(null)";
					// Up to the precision only: such text needs no terminator
					std::string bytes;
					while (bytes.size() < limit && *text != 0) bytes += *text++;
					std::u16string converted(u_mbtows(nullptr, bytes.c_str(), 0), u'\0');
					u_mbtows(converted.data(), bytes.c_str(), converted.size());
					put_text(converted.data(), converted.size() - 1, width, left);
				} else {
					const unichar_t *text = va_arg(args, const unichar_t *);
					if (text == nullptr) text = u"(null)";
					size_t len = 0;
					while (len < limit && text[len] != 0) ++len;
					put_text(text, len, width, left);
				}
				break;
			}
			case u'c':
			case u'C': {
				const int value = va_arg(args, int);
				const unichar_t ch = (narrow || (type == u'C' && !wide)) ? unichar_t((unsigned char)value) : unichar_t(value);
				put_text(&ch, 1, width, left);
				break;
			}
			case u'd':
			case u'i':
				if (longs >= 2) put_number("ll", va_arg(args, long long));
				else if (size) put_number("t", va_arg(args, ptrdiff_t));
				else if (longs == 1) put_number("l", va_arg(args, long));
				else if (narrow) put_number("", int(short(va_arg(args, int))));
				else put_number("", va_arg(args, int));
				break;
			case u'u':
			case u'x':
			case u'X':
			case u'o':
				if (longs >= 2) put_number("ll", va_arg(args, unsigned long long));
				else if (size) put_number("z", va_arg(args, size_t));
				else if (longs == 1) put_number("l", va_arg(args, unsigned long));
				else if (narrow) put_number("", unsigned((unsigned short)(va_arg(args, unsigned))));
				else put_number("", va_arg(args, unsigned));
				break;
			case u'e':
			case u'E':
			case u'f':
			case u'F':
			case u'g':
			case u'G':
			case u'a':
			case u'A':
				put_number("", va_arg(args, double));
				break;
			case u'p':
				put_number("", va_arg(args, void *));
				break;
			default:
				// Not a format: Windows prints it as it is
				put(type);
				break;
		}
	}

	if (count > 0) {
		dst[out < count ? out : count - 1] = 0;
	}
	return int(out);
}

inline int u_snprintf_u(unichar_t *dst, size_t count, const unichar_t *format, ...)
{
	va_list args;
	va_start(args, format);
	const int result = u_vsnprintf_u(dst, count, format, args);
	va_end(args);
	return result;
}

// Numbers only, which is all the game reads this way: a %s would need wide output.
inline int u_sscanf_u(const unichar_t *str, const unichar_t *format, ...)
{
	std::string text(u_wstomb(nullptr, str, 0), '\0');
	u_wstomb(text.data(), str, text.size());
	std::string narrow_format(u_wstomb(nullptr, format, 0), '\0');
	u_wstomb(narrow_format.data(), format, narrow_format.size());

	va_list args;
	va_start(args, format);
	const int result = vsscanf(text.c_str(), narrow_format.c_str(), args);
	va_end(args);
	return result;
}

#define u_vsnprintf_n(w, x, y, z) vsnprintf(w, x, y, z)

#endif // UNICHAR_H
