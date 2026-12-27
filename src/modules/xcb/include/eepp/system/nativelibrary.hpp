#ifndef EE_SYSTEM_NATIVELIBRARY_HPP
#define EE_SYSTEM_NATIVELIBRARY_HPP

#include <eepp/system/sys.hpp>
#include <initializer_list>

namespace EE::System {

/** A library of the system. It stays loaded, so its functions may be used until the process ends.
 */
class NativeLibrary {
  public:
	/** Loads the first of names that is available. */
	explicit NativeLibrary( std::initializer_list<const char*> names ) {
		for ( const char* name : names ) {
			if ( ( mHandle = Sys::loadObject( name, false ) ) )
				break;
		}
	}

	/** @return False if the library or the symbol is missing. */
	template <typename Symbol> bool bind( Symbol& symbol, const char* name ) const {
		symbol = mHandle ? reinterpret_cast<Symbol>( Sys::loadFunction( mHandle, name, false ) )
						 : nullptr;
		return symbol != nullptr;
	}

  private:
	void* mHandle{ nullptr };
};

} // namespace EE::System

#endif
