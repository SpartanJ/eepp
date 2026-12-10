#ifndef EE_VFS_DETAIL_PROVIDERTYPE_HPP
#define EE_VFS_DETAIL_PROVIDERTYPE_HPP

#include <eepp/vfs/provider.hpp>
#include <typeinfo>

namespace EE { namespace VFS { namespace detail {

/** @return Whether provider is exactly a T, not a subclass that may change its behavior. Takes a
 * reference: typeid of a dereferenced smart pointer evaluates a call, which clang reports as a
 * side effect. */
template <typename T> bool isExactProvider( const VFSProvider& provider ) {
	return typeid( provider ) == typeid( T );
}

}}} // namespace EE::VFS::detail

#endif
