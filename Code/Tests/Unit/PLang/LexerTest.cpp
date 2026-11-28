// SPDX-License-Identifier: Apache-2.0
// Copyright(c) 2026-Present Pen-NineCat(PenNineCat)
// https://github.com/Pen-NineCat

#include "PLang/Lex/Lexer.h"
#include "PLang/Lex/Token.hpp"

#include "../Common.hpp"

#include <gtest/gtest.h>
#include <initializer_list>
#include <string_view>
#include <variant>
#include <vector>

namespace Pxc::PLang::Test
{
	namespace
	{
		/// @brief Assert that the token type sequence matches exactly, including the final Eof.
		void ExpectTypes(const TokenList& tokens, std::initializer_list<TokenType> expected)
		{
			ASSERT_EQ(tokens.size(), expected.size());

			Usize index = 0;
			for (const TokenType type : expected)
			{
				EXPECT_EQ(tokens[index].Type, type) << "token at index " << index;
				++index;
			}
		}

		/// @brief String slice payload of the token at the given index.
		std::string_view TextAt(const std::vector<Token>& tokens, Usize index)
		{
			return std::get<std::string_view>(tokens[index].Payload);
		}

		/// @brief Numeric literal payload of the token at the given index.
		NumberLiteral NumberAt(const std::vector<Token>& tokens, Usize index)
		{
			return std::get<NumberLiteral>(tokens[index].Payload);
		}
	} // namespace

	TEST(Lexer, SampleFromAgentsMd)
	{
		// Expect: the full token sequence of the sample, with the println identifier and the
		// string payload located at the expected indices.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("import std.io;\n"
		                                   "\n"
		                                   "def main() -> int\n"
		                                   "{\n"
		                                   "\tI32 a = 0;\n"
		                                   "\tstring b = \"Hello,world\";\n"
		                                   "\tauto c = b + a;\n"
		                                   "\n"
		                                   // f-strings are not provided yet; the original sample used
		                                   // println(f"Hello,world,{a}")
		                                   "\tstd.io.println(\"Hello,world\");\n"
		                                   "\n"
		                                   "\treturn 0;\n"
		                                   "}\n",
		                                   &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::K_Import, TokenType::Ident, TokenType::Dot, TokenType::Ident, TokenType::Semi,
		              TokenType::K_Def, TokenType::Ident, TokenType::LParen, TokenType::RParen, TokenType::Arrow,
		              TokenType::Ident, TokenType::LBrace, TokenType::Ident, TokenType::Ident, TokenType::Eq,
		              TokenType::Int, TokenType::Semi, TokenType::Ident, TokenType::Ident, TokenType::Eq,
		              TokenType::String, TokenType::Semi, TokenType::K_Auto, TokenType::Ident, TokenType::Eq,
		              TokenType::Ident, TokenType::Plus, TokenType::Ident, TokenType::Semi, TokenType::Ident,
		              TokenType::Dot, TokenType::Ident, TokenType::Dot, TokenType::Ident, TokenType::LParen,
		              TokenType::String, TokenType::RParen, TokenType::Semi, TokenType::K_Return, TokenType::Int,
		              TokenType::Semi, TokenType::RBrace, TokenType::Eof });

		EXPECT_EQ(TextAt(tokens, 33), "println");
		EXPECT_EQ(TextAt(tokens, 35), "Hello,world");
	}

	TEST(Lexer, ArrowIsSingleToken)
	{
		// Expect: '->' is one Arrow token spanning two characters.
		Lexer lexer;

		DiagnosticLabelList diagnosticLabelList;
		const TokenList tokens = lexer.Tokenize("->", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Arrow, TokenType::Eof });
		EXPECT_EQ(tokens[0].Source.Length, 2);
	}

	// f-strings are not provided yet (the lexer branch is commented out); re-enable this
	// section together with that branch.
#if 0
	TEST(Lexer, FStringIsSingleToken)
	{
		// Expect: (disabled) f"..." would lex as one FString token.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("f\"Hello,{a}\"", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::FString, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "Hello,{a}");
	}

	TEST(Lexer, FStringWithNestedStringInHole)
	{
		// Expect: (disabled) a nested string inside a hole would stay inside the FString token.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"(f"{d["k"]}")", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::FString, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "{d[\"k\"]}");
	}
#endif

	TEST(Lexer, StringKeepsRawEscapeSequence)
	{
		// Expect: the escape sequence is kept raw in the string payload.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("ab\tc")", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::String, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "ab\\tc");
	}

	TEST(Lexer, InvalidStringEscapeIsError)
	{
		// Expect: an invalid escape reports the escape error and produces no string token.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("a\qc")", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
	}

	TEST(Lexer, StringEndingWithBackslashIsUnterminated)
	{
		// Expect: a string ending in a backslash before a newline reports the unterminated
		// string error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("\"ab\\\nnext", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00010_UnterminatedStringLiteral);
	}

	TEST(Lexer, FStringSplitsIntoIdentAndString)
	{
		// Expect: f"..." is split into an Ident 'f' followed by a String token.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("f\"Hello,{a}\"", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::String, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "f");
		EXPECT_EQ(TextAt(tokens, 1), "Hello,{a}");
	}

	TEST(Lexer, SpecOperatorTokens)
	{
		// Expect: ':=' '===' '!==' '??' '>>>=' and '...' each lex as one token with no diagnostics.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(":= === !== ?? >>>= ...", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::ColonEq, TokenType::EqEqEq, TokenType::BangEqEq, TokenType::QuestionQuestion,
		                      TokenType::ShrUEq, TokenType::Ellipsis, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, SpecKeywordsAreReserved)
	{
		// Expect: every listed word lexes as its keyword token, with no diagnostics.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("switch do friend with operator sizeof alignof noexcept implicit default delete",
		                                   &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::K_Switch, TokenType::K_Do, TokenType::K_Friend, TokenType::K_With, TokenType::K_Operator,
		              TokenType::K_Sizeof, TokenType::K_Alignof, TokenType::K_Noexcept, TokenType::K_Implicit,
		              TokenType::K_Default, TokenType::K_Delete, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, DotsAreNotEllipsis)
	{
		// Expect: '.' and '..' split into Dot tokens; only '...' becomes Ellipsis.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(". .. ...", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Dot, TokenType::Dot, TokenType::Dot, TokenType::Ellipsis, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, CharDecodesCodePoint)
	{
		// Expect: each character literal decodes to its code point.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"('a' '\n' '\x41' '\u{4F60}')", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Char, TokenType::Char, TokenType::Char, TokenType::Char, TokenType::Eof });
		EXPECT_EQ(std::get<char32_t>(tokens[0].Payload), U'a');
		EXPECT_EQ(std::get<char32_t>(tokens[1].Payload), U'\n');
		EXPECT_EQ(std::get<char32_t>(tokens[2].Payload), U'A');
		EXPECT_EQ(std::get<char32_t>(tokens[3].Payload), U'\u4F60');
	}

	TEST(Lexer, RadixIntegerLiterals)
	{
		// Expect: hex, binary and octal literals keep their source text.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("0x1F 0b1010 0o755", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Int, TokenType::Int, TokenType::Int, TokenType::Eof });
		EXPECT_EQ(NumberAt(tokens, 0).Text, "0x1F");
		EXPECT_EQ(NumberAt(tokens, 1).Text, "0b1010");
		EXPECT_EQ(NumberAt(tokens, 2).Text, "0o755");
	}

	TEST(Lexer, UnderscoreSeparators)
	{
		// Expect: underscores between digits are accepted and kept in the text.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1_000_000", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Int, TokenType::Eof });
		EXPECT_EQ(NumberAt(tokens, 0).Text, "1_000_000");
	}

	TEST(Lexer, NumberSuffixes)
	{
		// Expect: suffixes are recorded separately and excluded from the literal text.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1u 1l 1ul 1.0f 1.0", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Int, TokenType::Int, TokenType::Int, TokenType::Float, TokenType::Float,
		              TokenType::Eof });
		EXPECT_EQ(NumberAt(tokens, 0).Suffix, LiteralSuffix::U32);
		EXPECT_EQ(NumberAt(tokens, 1).Suffix, LiteralSuffix::I64);
		EXPECT_EQ(NumberAt(tokens, 2).Suffix, LiteralSuffix::U64);
		EXPECT_EQ(NumberAt(tokens, 3).Suffix, LiteralSuffix::F32);
		EXPECT_EQ(NumberAt(tokens, 4).Suffix, LiteralSuffix::None);

		// The suffix is not part of the literal text.
		EXPECT_EQ(NumberAt(tokens, 0).Text, "1");
		EXPECT_EQ(NumberAt(tokens, 3).Text, "1.0");
	}

	TEST(Lexer, FloatNeedsDigitsOnBothSides)
	{
		// Expect: '1.' is Int followed by Dot and '.5' is Dot followed by Int; only '3.14'
		// becomes a Float.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1. .5 3.14", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Int, TokenType::Dot, TokenType::Dot, TokenType::Int, TokenType::Float,
		              TokenType::Eof });
		EXPECT_EQ(NumberAt(tokens, 4).Text, "3.14");
	}

	TEST(Lexer, LeadingZeroIsError)
	{
		// Expect: a leading zero reports the numeric literal position error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("012", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		EXPECT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	TEST(Lexer, GluedIdentifierIsError)
	{
		// Expect: a number immediately followed by an identifier reports the numeric literal
		// position error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("123abc", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		EXPECT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	TEST(Lexer, UnterminatedStringIsErrorAndScanContinues)
	{
		// Expect: the unterminated string reports an error and scanning resumes on the next
		// line, producing the identifier.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("\"abc\nvar", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00010_UnterminatedStringLiteral);
	}

	TEST(Lexer, CommentsAreSkipped)
	{
		// Expect: line, block and documentation comments are skipped, leaving the two
		// identifiers.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens =
		    lexer.Tokenize("// line comment\n/* block\ncomment */ a /*b*/ c /// doc\n", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "a");
		EXPECT_EQ(TextAt(tokens, 1), "c");
	}

	TEST(Lexer, Utf8ColumnsCountCodePoints)
	{
		// Expect: columns count code points rather than bytes, so the final Eof sits at
		// column 14. Non-ASCII identifiers currently report an error, which this test ignores.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("int \xE4\xB8\xAD = \"\xE4\xB8\xAD\xE6\x96\x87\";", &diagnosticLabelList, false);

		ASSERT_GE(tokens.size(), 5);
		EXPECT_EQ(tokens[4].Type, TokenType::Eof);
		EXPECT_EQ(tokens[4].Source.Column, 14);
	}

	TEST(Lexer, BomAndCrLf)
	{
		// Expect: the BOM is skipped, and CRLF advances the line while keeping column 1.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("\xEF\xBB\xBFint a = 1;\r\nint b = 2;\r\n", &diagnosticLabelList, false);

		ASSERT_GE(tokens.size(), 11);
		EXPECT_EQ(tokens[0].Type, TokenType::Ident);
		EXPECT_EQ(tokens[0].Source.Line, 1);
		EXPECT_EQ(tokens[0].Source.Column, 1);
		EXPECT_EQ(tokens[0].Source.Offset, 3);

		EXPECT_EQ(tokens[5].Type, TokenType::Ident);
		EXPECT_EQ(tokens[5].Source.Line, 2);
		EXPECT_EQ(tokens[5].Source.Column, 1);
	}

	TEST(Lexer, VarIsNoLongerKeyword)
	{
		// Expect: 'var' is a plain identifier.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("var", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "var");
	}

	// ---- Operators: longest match, and no token the language does not define ----

	TEST(Lexer, ColonTokensAreDistinct)
	{
		// Expect: ':' '=' ':' ':' glue only into := and ::, so ':::' is '::' followed by ':'.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(":= : :: :::", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::ColonEq, TokenType::Colon, TokenType::ColonColon, TokenType::ColonColon,
		                      TokenType::Colon, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, OperatorLongestMatch)
	{
		// Expect: a run of '>' splits into the longest tokens the table has, in source order.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(">>>= >>> >> >", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::ShrUEq, TokenType::ShrU, TokenType::Shr, TokenType::Gt, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, UndefinedSymbolsAreReported)
	{
		// Expect: '@', '#' and the backtick are not operators, so each reports the symbol error
		// and produces no token.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("@ # `", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 3);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E0006_UndefinedSymbol);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E0006_UndefinedSymbol);
		EXPECT_EQ(diagnosticLabelList[2].Code, DiagnosticCode::E0006_UndefinedSymbol);
	}

	TEST(Lexer, NullableChainHasNoCompositeToken)
	{
		// Expect: there is no '?(' token, so it is Question then LParen; '?[' and '?.' are single
		// tokens of their own.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("a?(1) b?[0] c?.d", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Ident, TokenType::Question, TokenType::LParen, TokenType::Int, TokenType::RParen,
		              TokenType::Ident, TokenType::QuestionLBracket, TokenType::Int, TokenType::RBracket,
		              TokenType::Ident, TokenType::QuestionDot, TokenType::Ident, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	// ---- Keywords: the reserved-word set, and what is no longer part of it ----

	TEST(Lexer, RemovedKeywordsAreIdentifiers)
	{
		// Expect: 'match', 'throws' and 'value' are no longer keywords; they lex as identifiers.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("match throws value", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "match");
		EXPECT_EQ(TextAt(tokens, 1), "throws");
		EXPECT_EQ(TextAt(tokens, 2), "value");
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, RemovedOperatorsSplit)
	{
		// Expect: neither '++' nor '--' is a token, so each splits into two single-character
		// tokens.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("++ --", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Plus, TokenType::Plus, TokenType::Minus, TokenType::Minus, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, RetainedKeywordsStillReserved)
	{
		// Expect: 'override' and 'final' are keywords, and 'union' / 'new' are still reserved
		// although the language no longer uses them.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("override final union new throw try catch", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::K_Override, TokenType::K_Final, TokenType::K_Union, TokenType::K_New, TokenType::K_Throw,
		              TokenType::K_Try, TokenType::K_Catch, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, SpecKeywordTableIsComplete)
	{
		// Expect: every reserved word lexes as one keyword token, in the order written below, and
		// none of the set falls through to Ident.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("module import using friend with "
		                                   "class interface enum def operator "
		                                   "template requires concept "
		                                   "public internal private protected "
		                                   "abstract "
		                                   "static virtual constexpr implicit "
		                                   "final override "
		                                   "default delete "
		                                   "noexcept "
		                                   "dyn ref const mov auto this "
		                                   "if else while do for break continue return switch case unsafe try catch "
		                                   "true false null "
		                                   "as is sizeof alignof throw",
		                                   &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::K_Module, TokenType::K_Import, TokenType::K_Using, TokenType::K_Friend,
		              TokenType::K_With, TokenType::K_Class, TokenType::K_Interface, TokenType::K_Enum, TokenType::K_Def,
		              TokenType::K_Operator, TokenType::K_Template, TokenType::K_Requires, TokenType::K_Concept,
		              TokenType::K_Public, TokenType::K_Internal, TokenType::K_Private, TokenType::K_Protected,
		              TokenType::K_Abstract, TokenType::K_Static, TokenType::K_Virtual, TokenType::K_Constexpr,
		              TokenType::K_Implicit, TokenType::K_Final, TokenType::K_Override, TokenType::K_Default,
		              TokenType::K_Delete, TokenType::K_Noexcept, TokenType::K_Dyn, TokenType::K_Ref, TokenType::K_Const,
		              TokenType::K_Mov, TokenType::K_Auto, TokenType::K_This, TokenType::K_If, TokenType::K_Else,
		              TokenType::K_While, TokenType::K_Do, TokenType::K_For, TokenType::K_Break, TokenType::K_Continue,
		              TokenType::K_Return, TokenType::K_Switch, TokenType::K_Case, TokenType::K_Unsafe, TokenType::K_Try,
		              TokenType::K_Catch, TokenType::K_True, TokenType::K_False, TokenType::K_Null, TokenType::K_As,
		              TokenType::K_Is, TokenType::K_Sizeof, TokenType::K_Alignof, TokenType::K_Throw, TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, KeywordCasingIsSignificant)
	{
		// Expect: keywords are lowercase only, so 'Module' and 'IF' are identifiers; a built-in
		// type name such as 'Int' or 'string' is an ordinary identifier too.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("Module IF TRUE Int string", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Ident,
		              TokenType::Eof });
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	// ---- Identifiers: ASCII only, '_' included ----

	TEST(Lexer, IdentifierFormIsAsciiOnly)
	{
		// Expect: an identifier starts with an ASCII letter or '_', continues with ASCII letters,
		// digits or '_', and '_' on its own is an identifier.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("_ _9 abc ABC a1_b", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Ident,
		              TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "_");
		EXPECT_EQ(TextAt(tokens, 1), "_9");
		EXPECT_EQ(TextAt(tokens, 4), "a1_b");
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, NonAsciiIdentifierIsError)
	{
		// Expect: a non-ASCII code point outside a literal or comment reports the position error
		// and produces no token; the rest of the line still lexes.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("int \xE4\xB8\xAD = 1;", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Eq, TokenType::Int, TokenType::Semi, TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00020_InvalidNonASCIICodepointPosition);
	}

	// ---- Numeric literals: radix, separators, exponent, suffix ----

	TEST(Lexer, RadixLiteralsRequireDigits)
	{
		// Expect: a radix prefix with no digit after it reports the literal position error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("0x 0b 0o", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 3);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[2].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	TEST(Lexer, RadixPrefixGlueReportsOnce)
	{
		// Expect: a radix prefix glued to letters reports the literal position error once per
		// literal, not once for the glue and once for the missing digit.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("0xGG 0b2 0xz", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 3);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[2].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	TEST(Lexer, RadixDigitOutOfRangeIsError)
	{
		// Expect: a digit the radix cannot hold ends the literal and reports the position error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("0b102 0o778", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 2);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	TEST(Lexer, UnderscoreMustSitBetweenDigits)
	{
		// Expect: a trailing or doubled underscore reports the separator error and drops the
		// literal; '_1' is an identifier, not a number.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1_ 1__2 _1 0x_1", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "_1");
		ASSERT_EQ(diagnosticLabelList.size(), 3);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00018_InvalidNumericSeparatorsPosition);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00018_InvalidNumericSeparatorsPosition);
		EXPECT_EQ(diagnosticLabelList[2].Code, DiagnosticCode::E00018_InvalidNumericSeparatorsPosition);
	}

	TEST(Lexer, FloatExponentRequiresDigits)
	{
		// Expect: '1e10', '1.5e-3' and '1E+4' are floats kept verbatim; a bare 'e' reports the
		// literal position error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1e10 1.5e-3 1E+4 1e", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Float, TokenType::Float, TokenType::Float, TokenType::Eof });
		EXPECT_EQ(NumberAt(tokens, 0).Text, "1e10");
		EXPECT_EQ(NumberAt(tokens, 1).Text, "1.5e-3");
		EXPECT_EQ(NumberAt(tokens, 2).Text, "1E+4");
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	TEST(Lexer, MemberAccessAfterInteger)
	{
		// Expect: '.' joins the number only when a digit follows it, so '1.toString()' is
		// Int Dot Ident.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1.toString()", &diagnosticLabelList, false);

		ExpectTypes(tokens,
		            { TokenType::Int, TokenType::Dot, TokenType::Ident, TokenType::LParen, TokenType::RParen,
		              TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 2), "toString");
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, UppercaseLiteralSuffixIsRejected)
	{
		// Expect: the integer suffixes are 'u', 'l' and 'ul' and the float suffix is 'f', all
		// lowercase; an upper-case one is not absorbed and reports the literal position error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("1U 1L 1UL 1.0F", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 4);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[2].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
		EXPECT_EQ(diagnosticLabelList[3].Code, DiagnosticCode::E00019_InvalidNumericLiteralPosition);
	}

	// ---- String and character literals: payload and escape validation ----

	TEST(Lexer, AcceptedEscapesAreAllValid)
	{
		// Expect: \\ \" \' \0 \a \b \f \n \r \t \v, \xNN and \u{...} are the whole escape set;
		// all of them are accepted, and the payload keeps the escape text raw.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("\\ \" \' \0 \a \b \f \n \r \t \v \x41 \u{4F60}")",
		                                   &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::String, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), R"(\\ \" \' \0 \a \b \f \n \r \t \v \x41 \u{4F60})");
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, UnicodeEscapeRejectsBadForms)
	{
		// Expect: '\u{...}' takes 1 to 6 hex digits with a value at most 0x10FFFF; an empty, a
		// 7-digit and an out-of-range form each report the escape error and produce no string
		// token, while a valid form on the same line still does.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("a\u{}b" "a\u{1234567}b" "a\u{110000}b" "a\u{4F60}b")",
		                                   &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::String, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), R"(a\u{4F60}b)");
		ASSERT_EQ(diagnosticLabelList.size(), 3);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
		EXPECT_EQ(diagnosticLabelList[2].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
	}

	TEST(Lexer, HexEscapeNeedsTwoDigits)
	{
		// Expect: '\x' takes exactly two hex digits, so '\x4' reports the escape error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("a\x4")", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
	}

	TEST(Lexer, UnicodeEscapeNeedsBrace)
	{
		// Expect: '\u' must be followed by '{', so '\u4F60' reports the escape error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("a\u4F60")", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
	}

	TEST(Lexer, CharLiteralTakesExactlyOneCodePoint)
	{
		// Expect: a character literal holds exactly one code point, so an empty and a
		// two-code-point literal both report the codepoint error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("'' 'ab'", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 2);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00015_InvalidCharCodepoint);
		EXPECT_EQ(diagnosticLabelList[1].Code, DiagnosticCode::E00015_InvalidCharCodepoint);
	}

	TEST(Lexer, CharLiteralAcceptsNonAscii)
	{
		// Expect: a non-ASCII code point is allowed inside a character literal and is decoded to
		// the corresponding Char token.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("'\xE4\xB8\xAD'", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Char, TokenType::Eof });
		EXPECT_EQ(std::get<char32_t>(tokens[0].Payload), U'\u4E2D');
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, UnterminatedCharLiteralIsError)
	{
		// Expect: a character literal that runs into the line end reports the unterminated error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("'a", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00014_UnterminatedCharLiteral);
	}

	TEST(Lexer, CharEscapeIsValidated)
	{
		// Expect: a character literal shares the string escape table, so '\q' is an error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"('\q')", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00016_InvalidEscapeSequences);
	}

	// ---- Comments: skipped by default, not nested, emitted on request ----

	TEST(Lexer, BlockCommentDoesNotNest)
	{
		// Expect: the first '*/' closes the comment, so the second '/*' is still inside it and
		// only the trailing identifier is left.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("/* /* */ a", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "a");
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, UnterminatedBlockCommentIsError)
	{
		// Expect: a block comment without '*/' reports the unterminated comment error.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("/* abc", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Eof });
		ASSERT_EQ(diagnosticLabelList.size(), 1);
		EXPECT_EQ(diagnosticLabelList[0].Code, DiagnosticCode::E00017_UnterminatedCommentLiteral);
	}

	TEST(Lexer, CommentTokensAreEmittedOnDemand)
	{
		// Expect: comments are whitespace by default; the switch turns them into tokens in source
		// order without changing the rest of the stream.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const std::string_view source = "a // line\n/* block */ b";

		const auto withoutComments = lexer.Tokenize(source, &diagnosticLabelList, false);
		ExpectTypes(withoutComments, { TokenType::Ident, TokenType::Ident, TokenType::Eof });

		const auto withComments = lexer.Tokenize(source, &diagnosticLabelList, true);
		ExpectTypes(withComments,
		            { TokenType::Ident, TokenType::LineComment, TokenType::BlockComment, TokenType::Ident,
		              TokenType::Eof });

		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	TEST(Lexer, CommentMarkersInsideStringStayText)
	{
		// Expect: comments are recognised between tokens only, so the markers inside the string
		// stay part of its payload.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize(R"("// /* not a comment */")", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::String, TokenType::Eof });
		EXPECT_EQ(TextAt(tokens, 0), "// /* not a comment */");
		EXPECT_EMPTY_DIAGNOSTIC_LABELS(diagnosticLabelList);
	}

	// ---- Whitespace and line ends ----

	TEST(Lexer, CrAloneCountsAsNewline)
	{
		// Expect: a lone '\r' ends the line like '\n' does.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("a\rb\rc", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(tokens[0].Source.Line, 1);
		EXPECT_EQ(tokens[1].Source.Line, 2);
		EXPECT_EQ(tokens[2].Source.Line, 3);
		EXPECT_EQ(tokens[2].Source.Column, 1);
	}

	TEST(Lexer, VerticalTabAndFormFeedAreWhitespace)
	{
		// Expect: '\v' and '\f' separate tokens without ending the line.
		Lexer lexer;
		DiagnosticLabelList diagnosticLabelList;
		const auto tokens = lexer.Tokenize("a\vb\fc", &diagnosticLabelList, false);

		ExpectTypes(tokens, { TokenType::Ident, TokenType::Ident, TokenType::Ident, TokenType::Eof });
		EXPECT_EQ(tokens[1].Source.Line, 1);
		EXPECT_EQ(tokens[1].Source.Column, 3);
		EXPECT_EQ(tokens[2].Source.Column, 5);
	}
} // namespace Pxc::PLang::Test
