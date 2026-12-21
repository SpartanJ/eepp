#ifndef ECODE_GITDIFF_HPP
#define ECODE_GITDIFF_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ecode {

enum class GitLineChange : std::uint8_t { None, Added, Modified };

struct GitLineDecoration {
	GitLineChange change{ GitLineChange::None };
	bool deletedBefore{ false };
};

struct ComputedGitLineDiff {
	struct Block {
		std::size_t first;
		std::size_t last;
	};

	std::vector<GitLineDecoration> lines;
	std::vector<Block> blocks;
	bool deletedAtEOF{ false };

	std::optional<std::size_t> findChangeLine( std::size_t cursor, std::size_t lineCount,
											   bool forward ) const;
};

void normalizeGitDiffText( std::string& text );

ComputedGitLineDiff computeGitLineDiff( std::string_view baseline, std::string_view current );

} // namespace ecode

#endif // ECODE_GITDIFF_HPP
