#ifndef ECODE_BUILDDIAGNOSTICLINES_HPP
#define ECODE_BUILDDIAGNOSTICLINES_HPP

#include <eepp/core/string.hpp>
#include <map>
#include <optional>
#include <vector>

using namespace EE;

namespace ecode {

// Compiler positions are zero-based internally and refer to the build's original source.
class BuildDiagnosticLines {
  public:
	struct Edit {
		Int64 first;
		Int64 last;
		Int64 insertedLines;
		bool preservesLastLine;
	};

	struct Diagnostic {
		Int64 buildLine;
		String message;
	};

	using Lines = std::map<Int64, Diagnostic>;

	void invalidate() {
		mInvalid = true;
		mLines.clear();
		mEdits.clear();
	}

	void apply( Edit edit, bool building ) {
		if ( mInvalid )
			return;
		if ( building ) {
			if ( mEdits.size() >= 512 )
				invalidate();
			else
				mEdits.push_back( edit );
			return;
		}
		Lines updated;
		while ( !mLines.empty() ) {
			auto node = mLines.extract( mLines.begin() );
			if ( auto line = remap( node.key(), edit ) ) {
				node.key() = *line;
				updated.insert( std::move( node ) );
			}
		}
		mLines.swap( updated );
	}

	void add( Int64 line, const String& message ) {
		if ( mInvalid )
			return;
		std::optional<Int64> current = line;
		for ( const auto& edit : mEdits ) {
			current = remap( *current, edit );
			if ( !current )
				return;
		}
		mLines.try_emplace( *current, line, message );
	}

	void finish() { mEdits.clear(); }

	const Lines& lines() const { return mLines; }

  private:
	Lines mLines;
	std::vector<Edit> mEdits;
	bool mInvalid{ false };

	static std::optional<Int64> remap( Int64 line, const Edit& edit ) {
		if ( line < edit.first )
			return line;
		if ( line > edit.last || ( edit.preservesLastLine && line == edit.last ) )
			return line + edit.insertedLines - ( edit.last - edit.first );
		return std::nullopt;
	}
};

} // namespace ecode

#endif
