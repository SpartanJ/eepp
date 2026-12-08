#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include "mtpapi.hpp"

#include <eepp/system/sys.hpp>

namespace EE { namespace VFS { namespace MTP {

using System::Sys;

const MTPAPI& MTPAPI::get() {
	static const MTPAPI api;
	return api;
}

MTPAPI::MTPAPI() : mLibrary( Sys::loadObject( "libmtp.so.9", false ) ) {
	if ( !mLibrary )
		return;
	auto load = [this]( auto& function, const char* name ) {
		function = reinterpret_cast<std::decay_t<decltype( function )>>(
			Sys::loadFunction( mLibrary, name, false ) );
		return function != nullptr;
	};
	void ( *init )(){};
	if ( !load( init, "LIBMTP_Init" ) || !load( detect, "LIBMTP_Detect_Raw_Devices" ) ||
		 !load( open, "LIBMTP_Open_Raw_Device_Uncached" ) ||
		 !load( release, "LIBMTP_Release_Device" ) || !load( getStorage, "LIBMTP_Get_Storage" ) ||
		 !load( getFiles, "LIBMTP_Get_Files_And_Folders" ) ||
		 !load( getFile, "LIBMTP_Get_Filemetadata" ) ||
		 !load( destroyFile, "LIBMTP_destroy_file_t" ) ||
		 !load( download, "LIBMTP_Get_File_To_File_Descriptor" ) ||
		 !load( upload, "LIBMTP_Send_File_From_Handler" ) ||
		 !load( setFilename, "LIBMTP_Set_File_Name" ) ||
		 !load( deleteObject, "LIBMTP_Delete_Object" ) ||
		 !load( createFolder, "LIBMTP_Create_Folder" ) ||
		 !load( errors, "LIBMTP_Get_Errorstack" ) ||
		 !load( clearErrors, "LIBMTP_Clear_Errorstack" ) ) {
		Sys::unloadObject( mLibrary );
		mLibrary = nullptr;
		return;
	}

	load( hasCapability, "LIBMTP_Check_Capability" );
	load( getPartial, "LIBMTP_GetPartialObject" );
	load( getChildren, "LIBMTP_Get_Children" );
	load( getString, "LIBMTP_Get_String_From_Object" );
	init();
}

}}} // namespace EE::VFS::MTP
#endif
