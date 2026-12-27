#ifndef EE_CLIPBOARD_DATACONTROLPROTOCOL_HPP
#define EE_CLIPBOARD_DATACONTROLPROTOCOL_HPP

#include <array>
#include <eepp/config.hpp>
#include <wayland-client-core.h>

namespace EE::System::Clipboard::Private {

/** The interfaces of ext-data-control-v1 and of zwlr-data-control-v1, which it comes from. They
 * have the same requests and events, except that version 1 of the latter has no primary selection.
 * libwayland keeps pointers to the interfaces, so this must outlive the display connection. */
class DataControlProtocol {
  public:
	struct Manager {
		enum Request : Uint32 { CreateDataSource, GetDataDevice, Destroy };
	};

	struct Device {
		enum Request : Uint32 { SetSelection, Destroy, SetPrimarySelection };

		struct Listener {
			void ( *dataOffer )( void*, wl_proxy* device, wl_proxy* offer );
			void ( *selection )( void*, wl_proxy* device, wl_proxy* offer );
			void ( *finished )( void*, wl_proxy* device );
			void ( *primarySelection )( void*, wl_proxy* device, wl_proxy* offer );
		};
	};

	struct Source {
		enum Request : Uint32 { Offer, Destroy };

		struct Listener {
			void ( *send )( void*, wl_proxy* source, const char* mimeType, int32_t fd );
			void ( *cancelled )( void*, wl_proxy* source );
		};
	};

	struct Offer {
		enum Request : Uint32 { Receive, Destroy };

		struct Listener {
			void ( *offer )( void*, wl_proxy* offer, const char* mimeType );
		};
	};

	DataControlProtocol( const DataControlProtocol& ) = delete;
	DataControlProtocol& operator=( const DataControlProtocol& ) = delete;

	/** @param seat The interface of wl_seat, in libwayland-client. */
	static DataControlProtocol ext( const wl_interface* seat ) {
		return { seat,
				 1,
				 { "ext_data_control_manager_v1", "ext_data_control_device_v1",
				   "ext_data_control_source_v1", "ext_data_control_offer_v1" } };
	}

	static DataControlProtocol wlr( const wl_interface* seat ) {
		return { seat,
				 2,
				 { "zwlr_data_control_manager_v1", "zwlr_data_control_device_v1",
				   "zwlr_data_control_source_v1", "zwlr_data_control_offer_v1" } };
	}

	wl_interface manager;
	wl_interface device;
	wl_interface source;
	wl_interface offer;

  private:
	DataControlProtocol( const wl_interface* seat, int version,
						 const std::array<const char*, 4>& names ) :
		manager{ names[0], version, 3, mManagerRequests.data(), 0, nullptr },
		device{ names[1], version, 3, mDeviceRequests.data(), 4, mDeviceEvents.data() },
		source{ names[2], version, 2, mSourceRequests.data(), 2, mSourceEvents.data() },
		offer{ names[3], version, 2, mOfferRequests.data(), 1, mOfferEvents.data() },
		mSourceType{ &source },
		mDeviceTypes{ &device, seat },
		mOfferType{ &offer },
		mManagerRequests{ { { "create_data_source", "n", mSourceType.data() },
							{ "get_data_device", "no", mDeviceTypes.data() },
							{ "destroy", "", mNoTypes.data() } } },
		mDeviceRequests{ { { "set_selection", "?o", mSourceType.data() },
						   { "destroy", "", mNoTypes.data() },
						   { "set_primary_selection", "?o", mSourceType.data() } } },
		mDeviceEvents{ { { "data_offer", "n", mOfferType.data() },
						 { "selection", "?o", mOfferType.data() },
						 { "finished", "", mNoTypes.data() },
						 { "primary_selection", "?o", mOfferType.data() } } },
		mSourceRequests{
			{ { "offer", "s", mNoTypes.data() }, { "destroy", "", mNoTypes.data() } } },
		mSourceEvents{
			{ { "send", "sh", mNoTypes.data() }, { "cancelled", "", mNoTypes.data() } } },
		mOfferRequests{
			{ { "receive", "sh", mNoTypes.data() }, { "destroy", "", mNoTypes.data() } } },
		mOfferEvents{ { { "offer", "s", mNoTypes.data() } } } {}

	std::array<const wl_interface*, 2> mNoTypes{};
	std::array<const wl_interface*, 1> mSourceType;
	std::array<const wl_interface*, 2> mDeviceTypes;
	std::array<const wl_interface*, 1> mOfferType;
	std::array<wl_message, 3> mManagerRequests;
	std::array<wl_message, 3> mDeviceRequests;
	std::array<wl_message, 4> mDeviceEvents;
	std::array<wl_message, 2> mSourceRequests;
	std::array<wl_message, 2> mSourceEvents;
	std::array<wl_message, 2> mOfferRequests;
	std::array<wl_message, 1> mOfferEvents;
};

} // namespace EE::System::Clipboard::Private

#endif
