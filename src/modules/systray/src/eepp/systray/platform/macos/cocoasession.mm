#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_MACOS

#include "cocoasession.hpp"

#include "../../trayimage.hpp"
#include <cstring>

#import <AppKit/AppKit.h>

using EE::System::SystemTray::TrayMenuItemId;
using EE::System::SystemTray::Private::CocoaSession;

/** Forwards status item and menu actions to the session that owns this target. */
@interface EESystemTrayTarget : NSObject {
  @public
	CocoaSession* session;
}
- (void)clicked:(id)sender;
- (void)selected:(NSMenuItem*)sender;
@end

@implementation EESystemTrayTarget
- (void)clicked:(id)sender {
	(void)sender;
	if ( session )
		session->clicked();
}

- (void)selected:(NSMenuItem*)sender {
	if ( session )
		session->selected( static_cast<TrayMenuItemId>( [sender tag] ) );
}
@end

namespace EE::System::SystemTray::Private {

namespace {

/** Menu bar icons are 18 points high. */
constexpr CGFloat IconPoints = 18;

constexpr TrayCapabilities Capabilities =
	TrayCapability::Activation | TrayCapability::DoubleClick | TrayCapability::SecondaryActivation |
	TrayCapability::ToolTip | TrayCapability::ContextMenu | TrayCapability::TemplateImage;

NSString* string( const std::string& text ) {
	return [NSString stringWithUTF8String:text.c_str()] ?: @"";
}

/** An image with 1x and 2x representations, so AppKit picks the display's density. */
NSImage* makeImage( const IconSnapshot& icon ) {
	if ( !icon.hasImages() )
		return nil;
	NSImage* image =
		[[[NSImage alloc] initWithSize:NSMakeSize( IconPoints, IconPoints )] autorelease];
	for ( Uint32 scale : { 1u, 2u } ) {
		const Uint32 pixels = static_cast<Uint32>( IconPoints ) * scale;
		const ImageData data = TrayImage::fit( icon, pixels, pixels );
		NSBitmapImageRep* rep =
			[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
													pixelsWide:data.width
													pixelsHigh:data.height
												 bitsPerSample:8
											   samplesPerPixel:4
													  hasAlpha:YES
													  isPlanar:NO
												colorSpaceName:NSDeviceRGBColorSpace
												  bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
												   bytesPerRow:data.width * 4
												  bitsPerPixel:32];
		if ( !rep )
			continue;
		std::memcpy( [rep bitmapData], data.rgba.data(), data.rgba.size() );
		[rep setSize:NSMakeSize( IconPoints, IconPoints )];
		[image addRepresentation:rep];
		[rep release];
	}
	[image setTemplate:icon.templateImage ? YES : NO];
	return image;
}

NSMenu* makeMenu( const MenuSnapshot& snapshot, TrayMenuItemId parent,
				  EESystemTrayTarget* target ) {
	NSMenu* menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
	// The canonical model decides which items are enabled.
	[menu setAutoenablesItems:NO];
	snapshot.forEachChild( parent, [&]( const MenuItemSnapshot& item ) {
		NSMenuItem* entry;
		if ( item.type == TrayMenuItemType::Separator ) {
			entry = [NSMenuItem separatorItem];
		} else {
			entry = [[[NSMenuItem alloc] initWithTitle:string( item.label )
												action:nil
										 keyEquivalent:@""] autorelease];
			[entry setEnabled:item.enabled ? YES : NO];
			if ( item.type == TrayMenuItemType::SubMenu ) {
				[entry setSubmenu:makeMenu( snapshot, item.id, target )];
			} else {
				[entry setTarget:target];
				[entry setAction:@selector( selected: )];
				[entry setTag:static_cast<NSInteger>( item.id )];
				if ( item.type == TrayMenuItemType::CheckBox ||
					 item.type == TrayMenuItemType::Radio )
					[entry setState:item.checked ? NSControlStateValueOn : NSControlStateValueOff];
			}
		}
		[entry setHidden:item.visible ? NO : YES];
		[menu addItem:entry];
	} );
	return menu;
}

} // namespace

struct CocoaSession::Native {
	NSStatusItem* item{ nil };
	EESystemTrayTarget* target{ nil };
	NSMenu* menu{ nil };
	/** Cleared on destruction: a menu opened by clicked() can outlive the session. */
	std::shared_ptr<bool> alive{ std::make_shared<bool>( true ) };
};

CocoaSession::CocoaSession( std::shared_ptr<IconLink> link, Uint64 epoch,
							std::shared_ptr<const IconSnapshot> snapshot ) :
	mNative( std::make_unique<Native>() ),
	mLink( std::move( link ) ),
	mIcon( std::move( snapshot ) ),
	mEpoch( epoch ) {
	@autoreleasepool {
		// The shared application object; this creates nothing if one exists already.
		[NSApplication sharedApplication];
		auto& native = *mNative;
		native.item =
			[[[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength] retain];
		if ( !native.item ) {
			mLink->status( mEpoch, TrayBackend::Cocoa, TrayState::Error, 0,
						   { TrayErrorCode::RegistrationFailed,
							 "Could not create the menu bar status item" } );
			return;
		}
		// Lets macOS remember the position the user gives the item.
		[native.item setAutosaveName:string( "eepp." + mIcon->id )];
		native.target = [[EESystemTrayTarget alloc] init];
		native.target->session = this;
		NSStatusBarButton* button = [native.item button];
		[button setTarget:native.target];
		[button setAction:@selector( clicked: )];
		[button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp |
							 NSEventMaskOtherMouseUp];
		apply( nullptr );
	}
	mLink->status( mEpoch, TrayBackend::Cocoa, TrayState::Registered, Capabilities );
}

CocoaSession::~CocoaSession() {
	@autoreleasepool {
		auto& native = *mNative;
		*native.alive = false;
		if ( native.target )
			native.target->session = nullptr;
		if ( native.item ) {
			[native.menu cancelTrackingWithoutAnimation];
			[native.item setMenu:nil];
			[[native.item button] setTarget:nil];
			[[NSStatusBar systemStatusBar] removeStatusItem:native.item];
			[native.item release];
		}
		[native.menu release];
		[native.target release];
	}
}

void CocoaSession::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	if ( !mNative->item )
		return;
	auto old = std::exchange( mIcon, std::move( snapshot ) );
	@autoreleasepool {
		apply( old.get() );
	}
}

void CocoaSession::apply( const IconSnapshot* old ) {
	auto& native = *mNative;
	NSStatusBarButton* button = [native.item button];
	const auto& icon = *mIcon;
	if ( !old || old->images != icon.images || old->templateImage != icon.templateImage ||
		 old->title != icon.title ) {
		NSImage* image = makeImage( icon );
		[button setImage:image];
		// Without an image, show the title so the item stays usable.
		[button setTitle:image ? @"" : string( icon.title.empty() ? icon.id : icon.title )];
	}
	if ( !old || old->toolTip != icon.toolTip || old->title != icon.title )
		[button setToolTip:string( icon.toolTip.empty() ? icon.title : icon.toolTip )];
	if ( !old || old->menu != icon.menu || old->interaction != icon.interaction ) {
		[native.menu release];
		native.menu =
			icon.menu ? [makeMenu( *icon.menu, TrayMenu::Root, native.target ) retain] : nil;
		// In menu mode AppKit opens the menu on any click; otherwise clicked() opens it.
		[native.item setMenu:icon.interaction == TrayInteraction::Menu ? native.menu : nil];
	}
}

void CocoaSession::clicked() {
	NSEvent* event = [NSApp currentEvent];
	const NSEventType type = event ? [event type] : NSEventTypeLeftMouseUp;
	TrayEvent trayEvent;
	// Screen coordinates with a top-left origin on the primary display, like other backends.
	const NSPoint location = [NSEvent mouseLocation];
	NSScreen* primary = [[NSScreen screens] firstObject];
	trayEvent.position = {
		static_cast<int>( location.x ),
		static_cast<int>( ( primary ? NSMaxY( [primary frame] ) : 0 ) - location.y ) };
	trayEvent.hasPosition = true;
	const bool control = event && ( [event modifierFlags] & NSEventModifierFlagControl );
	if ( type == NSEventTypeOtherMouseUp ) {
		trayEvent.type = TrayEventType::SecondaryActivate;
	} else if ( type == NSEventTypeRightMouseUp || control ) {
		if ( mNative->menu ) {
			// Open the menu as AppKit does for an attached menu, keeping primary activation.
			NSStatusItem* item = [mNative->item retain];
			NSMenu* menu = [mNative->menu retain];
			auto alive = mNative->alive;
			[item setMenu:menu];
			[[item button] performClick:nil];
			if ( *alive )
				[item setMenu:nil];
			[menu release];
			[item release];
			return;
		}
		trayEvent.type = TrayEventType::ContextMenu;
	} else {
		trayEvent.type = TrayEventType::Activate;
		if ( event && [event clickCount] == 2 ) {
			// AppKit reports the first click of a double click separately.
			trayEvent.type = TrayEventType::DoubleClick;
		}
	}
	mLink->event( mEpoch, std::move( trayEvent ) );
}

void CocoaSession::selected( TrayMenuItemId id ) {
	mLink->menuAction( mEpoch, id );
}

} // namespace EE::System::SystemTray::Private

#endif
