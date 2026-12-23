#ifndef EE_SYSTEM_SCOPEDOP_HPP
#define EE_SYSTEM_SCOPEDOP_HPP

#include <atomic>
#include <optional>
#include <type_traits>
#include <utility>

namespace EE { namespace System {

/** Runs startOp on construction and endOp on destruction. Pass nullptr to skip startOp.
 * The operations are stored by type, so no std::function is involved:
 * ScopedOp restore( nullptr, [&] { stream.seek( position ); } ); */
template <typename EndOp> class ScopedOp {
  public:
	template <typename StartOp>
	explicit ScopedOp( StartOp&& startOp, EndOp endOp ) : mEndOp( std::move( endOp ) ) {
		if constexpr ( !std::is_null_pointer_v<std::decay_t<StartOp>> )
			startOp();
	}

	~ScopedOp() { mEndOp(); }

	ScopedOp( const ScopedOp& ) = delete;

	ScopedOp& operator=( const ScopedOp& ) = delete;

  private:
	EndOp mEndOp;
};

/** Like ScopedOp, but both operations run only when cond is true. */
template <typename EndOp> class ScopedOpOptional {
  public:
	template <typename StartOp>
	explicit ScopedOpOptional( bool cond, StartOp&& startOp, EndOp endOp ) :
		cond( cond ), mEndOp( std::move( endOp ) ) {
		if constexpr ( !std::is_null_pointer_v<std::decay_t<StartOp>> ) {
			if ( cond )
				startOp();
		}
	}

	~ScopedOpOptional() {
		if ( cond )
			mEndOp();
	}

	ScopedOpOptional( const ScopedOpOptional& ) = delete;

	ScopedOpOptional& operator=( const ScopedOpOptional& ) = delete;

  private:
	bool cond;
	EndOp mEndOp;
};

/** Sets a bool and restores its previous value on destruction. Without an initial value it only
 * flips the bool on destruction. */
class BoolScopedOp {
  public:
	explicit BoolScopedOp( bool& boolRef ) : boolRef( boolRef ) {}

	explicit BoolScopedOp( bool& boolRef, bool initialVal ) :
		boolRef( boolRef ), previousVal( boolRef ) {
		boolRef = initialVal;
	}

	~BoolScopedOp() { boolRef = previousVal.value_or( !boolRef ); }

	BoolScopedOp( const BoolScopedOp& ) = delete;

	BoolScopedOp& operator=( const BoolScopedOp& ) = delete;

  private:
	bool& boolRef;
	std::optional<bool> previousVal;
};

/** Sets a bool and flips it on destruction, whatever its previous value was. ecode's plugins start
 * as loading, and rely on this to stop being so. */
class AtomicBoolScopedOp {
  public:
	explicit AtomicBoolScopedOp( std::atomic<bool>& boolRef ) : boolRef( boolRef ) {}

	explicit AtomicBoolScopedOp( std::atomic<bool>& boolRef, bool initialVal ) :
		boolRef( boolRef ) {
		boolRef = initialVal;
	}

	~AtomicBoolScopedOp() { boolRef = !boolRef; }

  private:
	std::atomic<bool>& boolRef;
};

/** Like BoolScopedOp, but when cond is false it neither reads nor writes the bool. */
class BoolScopedOpOptional {
  public:
	explicit BoolScopedOpOptional( bool cond, bool& boolRef ) : cond( cond ), boolRef( boolRef ) {}

	explicit BoolScopedOpOptional( bool cond, bool& boolRef, bool initialVal ) :
		cond( cond ), boolRef( boolRef ) {
		if ( cond ) {
			previousVal = boolRef;
			boolRef = initialVal;
		}
	}

	~BoolScopedOpOptional() {
		if ( cond )
			boolRef = previousVal.value_or( !boolRef );
	}

	BoolScopedOpOptional( const BoolScopedOpOptional& ) = delete;

	BoolScopedOpOptional& operator=( const BoolScopedOpOptional& ) = delete;

  private:
	bool cond;
	bool& boolRef;
	std::optional<bool> previousVal;
};

}} // namespace EE::System

#endif // EE_SYSTEM_SCOPEDOP_HPP
