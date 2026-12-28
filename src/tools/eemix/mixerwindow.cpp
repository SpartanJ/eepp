#include "mixerwindow.hpp"
#include "mixerslider.hpp"

#include <algorithm>
#include <cmath>
#include <eepp/scene/event.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uimenuradiobutton.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uisystemicontheme.hpp>
#include <eepp/ui/uitextview.hpp>
#include <utility>

namespace EEMix {

using namespace Audio;
using namespace EE::UI;
using namespace EE::Scene;

namespace {

String percent( float value ) {
	return String::toString( static_cast<int>( std::lround( value * 100.f ) ) ) + "%";
}

std::string_view name( const AudioEndpoint& value ) {
	return value.description.empty() ? value.name : value.description;
}
std::string_view name( const AudioCard& value ) {
	return value.description.empty() ? value.name : value.description;
}
std::string_view name( const AudioStream& value ) {
	return value.metadata.applicationName.empty() ? value.name : value.metadata.applicationName;
}

} // namespace

class MixerView::Row : public UILinearLayout {
  public:
	Row( MixerView& view, AudioObjectId id );
	void display( const AudioEndpoint&, bool compact );
	void display( const AudioStream& );
	void display( const AudioCard& );
	void monitor( bool active );
	void sample( const AudioMeterSample& );

  private:
	MixerView& mView;
	const AudioObjectId mId;
	UIImage* mImage{};
	UITextView* mName{};
	UITextView* mDetail{};
	UITextView* mValue{};
	UISlider* mVolume{};
	UIProgressBar* mPeak{};
	UIPushButton* mMute{};
	UIPushButton* mChoice{};
	UIPushButton* mDefault{};
	UIPushButton* mExpand{};
	UILinearLayout* mChannels{};
	UISlider* mBalance{};
	std::vector<UISlider*> mChannelSliders;
	std::vector<std::string> mChannelNames;
	std::vector<float> mChannelValues;
	std::string mIconName;
	std::string mSystemIcon;
	AudioManager::MeterSubscription mSubscription;
	bool mCanMeter{};
	bool mExpanded{};
	bool mSelectableDefault{};
	bool mVolumeDrag{};
	bool mMeterFailed{};

	void title( std::string_view text, std::string_view detail, const char* fallback,
				const std::string& icon );
	void control( const AudioControl* control );
	void channels();
	void select();
	void selectDefault();
	UIPopUpMenu* newMenu();
};

MixerView::Row::Row( MixerView& view, AudioObjectId id ) :
	UILinearLayout( "vbox", UIOrientation::Vertical ), mView( view ), mId( id ) {
	setParent( mView.mContent );
	setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
	addClass( "mixer-row" );
	mView.mScene.loadLayoutFromString( R"xml(
		<vbox lw="mp" lh="wc">
			<hbox lw="mp" lh="wc">
				<Image id="icon" lw="20dp" lh="20dp" layout_margin_right="8dp" />
				<TextView id="name" class="mixer-name" lw="0dp" lh="wc" layout_weight="1"
					text-overflow="ellipsis" />
				<PushButton id="default" lw="wc" lh="wc" />
				<PushButton id="choice" lw="wc" lh="wc" />
			</hbox>
			<hbox id="details" lw="mp" lh="wc">
				<TextView id="detail" class="mixer-detail" lw="0dp" lh="wc" layout_weight="1"
					layout_gravity="center_vertical" text-overflow="ellipsis" />
			</hbox>
			<hbox id="controls" lw="mp" lh="wc">
				<PushButton id="mute" lw="80dp" lh="wc" layout_gravity="center_vertical"
					layout_margin_right="6dp" />
				<MixerSlider id="volume" class="mixer-volume" lw="0dp" lh="32dp" layout_weight="1"
					layout_gravity="center_vertical" />
				<TextView id="value" class="mixer-value" lw="66dp" lh="wc" gravity="right"
					layout_gravity="center_vertical" />
				<PushButton id="expand" lw="wc" lh="wc" layout_gravity="center_vertical" />
			</hbox>
			<ProgressBar id="peak" class="mixer-peak" lw="mp" lh="7dp" />
			<vbox id="channels" lw="mp" lh="wc" />
		</vbox>
	)xml",
									   this );
	mImage = querySelector<UIImage>( "#icon" );
	mName = querySelector<UITextView>( "#name" );
	mDetail = querySelector<UITextView>( "#detail" );
	mValue = querySelector<UITextView>( "#value" );
	mVolume = querySelector<UISlider>( "#volume" );
	mMute = querySelector<UIPushButton>( "#mute" );
	mChoice = querySelector<UIPushButton>( "#choice" );
	mDefault = querySelector<UIPushButton>( "#default" );
	mExpand = querySelector<UIPushButton>( "#expand" );
	mChannels = querySelector<UILinearLayout>( "#channels" );
	mPeak = querySelector<UIProgressBar>( "#peak" );
	mPeak->setDisplayPercent( false );
	mPeak->setProgress( 0 );
	mPeak->setAccessibilityLabel( mView.mStrings.getString( "peak", "Signal peak" ) );
	mExpand->setText( mView.mStrings.getString( "channels", "Channels" ) );
	if ( mView.mPage == Page::Compact ) {
		auto* details = querySelector<UILinearLayout>( "#details" );
		mDefault->setParent( details );
		mChoice->setParent( details );
		mMute->setLayoutWidthPolicy( SizePolicy::WrapContent );
		mValue->setWidth( 48 );
	}
	mVolume->setClickStep( .01f );

	mVolume->on( Event::OnValueChange, [this]( const Event* ) {
		mVolumeDrag |= mVolume->isDragging();
		mView.mController.setVolume( mId, mVolume->getValue(), mVolumeDrag );
		mValue->setText( percent( mVolume->getValue() ) );
	} );
	mVolume->getSliderButton()->on( Event::OnDragStop, [this]( const Event* ) {
		if ( std::exchange( mVolumeDrag, false ) )
			mView.mController.setVolume( mId, mVolume->getValue(), false );
	} );
	mMute->onClick( [this]( const MouseEvent* ) { mView.mController.toggleMute( mId ); } );
	mChoice->onClick( [this]( const MouseEvent* ) { select(); } );
	mDefault->onClick( [this]( const MouseEvent* ) { selectDefault(); } );
	mExpand->onClick( [this]( const MouseEvent* ) {
		mExpanded = !mExpanded;
		channels();
	} );
}

void MixerView::Row::title( std::string_view text, std::string_view detail, const char* fallback,
							const std::string& icon ) {
	// Restrict untrusted hints to freedesktop icon names before passing them to the resolver.
	if ( mIconName != fallback || mSystemIcon != icon ) {
		mIconName = fallback;
		mSystemIcon = icon;
		auto* glyph = mView.mScene.findIcon( fallback );
		const auto safe =
			!icon.empty() && icon.size() <= 128 &&
			icon.find_first_not_of(
				"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._" ) ==
				std::string::npos;
		if ( mView.mIcons && safe )
			glyph = mView.mIcons->getIcon( { icon }, glyph );
		mImage->setDrawable( glyph ? glyph->createDrawableDp( 18, mView.mScene.getPixelDensity() )
								   : DrawablePtr{} );
	}
	const auto label = String::fromUtf8( text );
	if ( mName->getText() != label ) {
		mName->setText( label );
		mName->setTooltipText( label );
		mVolume->setAccessibilityLabel( label + " · " +
										mView.mStrings.getString( "volume", "Volume" ) );
		mMute->setAccessibilityLabel( label + " · " + mView.mStrings.getString( "mute", "Mute" ) );
	}
	mDetail->setText( String::fromUtf8( detail ) );
	mDetail->setVisible( !detail.empty() );
}

void MixerView::Row::display( const AudioEndpoint& value, bool compact ) {
	const auto& snapshot = mView.mController.state();
	const bool playback = value.direction == Direction::Playback;
	const bool isDefault =
		value.id == ( playback ? snapshot.defaultPlayback : snapshot.defaultCapture );
	auto detail =
		value.monitor ? mView.mStrings.getString( "monitor_source", "Monitor source" ) : String();
	if ( compact || mView.mPage == Page::Playback )
		detail = playback ? mView.mStrings.getString( "default_output", "Default output" )
						  : mView.mStrings.getString( "default_input", "Default input" );
	title( name( value ), detail.toUtf8(), playback ? "volume-up-fill" : "filetype-wav",
		   value.icon );
	control( &value.control );
	mSelectableDefault = compact;
	mDefault->setVisible( value.canSelectDefault );
	mDefault->setEnabled( value.canSelectDefault && ( compact || !isDefault ) );
	mDefault->setText( compact	   ? mView.mStrings.getString( "devices", "Devices ▾" )
					   : isDefault ? mView.mStrings.getString( "default", "Default" )
								   : mView.mStrings.getString( "make_default", "Make default" ) );
	mChoice->setVisible( !compact && !value.ports.empty() );
	mChoice->setText( mView.mStrings.getString( "port", "Port ▾" ) );
	const auto port = std::ranges::find( value.ports, value.activePort, &AudioChoice::key );
	mChoice->setTooltipText( port == value.ports.end() ? String()
													   : String::fromUtf8( port->description ) );
}

void MixerView::Row::display( const AudioStream& value ) {
	const auto& media = value.metadata.mediaName;
	title( name( value ), media != name( value ) ? std::string_view( media ) : std::string_view{},
		   value.direction == Direction::Playback ? "play-filled" : "filetype-wav",
		   value.metadata.icon );
	control( &value.control );
	mDefault->setVisible( false );
	mChoice->setVisible( value.canMove );
	const auto* endpoint = mView.mController.state().endpoint( value.endpoint );
	mChoice->setText( mView.mStrings.getString( "route", "Route ▾" ) );
	mChoice->setTooltipText( endpoint ? String::fromUtf8( name( *endpoint ) ) : String() );
}

void MixerView::Row::display( const AudioCard& value ) {
	const auto profile =
		std::ranges::find( value.profiles, value.activeProfile, &AudioChoice::key );
	title( name( value ),
		   profile == value.profiles.end() ? value.activeProfile : profile->description, "settings",
		   value.icon );
	control( nullptr );
	mDefault->setVisible( false );
	mChoice->setVisible( !value.profiles.empty() );
	mChoice->setText( mView.mStrings.getString( "profile", "Profile ▾" ) );
}

void MixerView::Row::control( const AudioControl* control ) {
	querySelector<UIWidget>( "#controls" )->setVisible( control != nullptr );
	if ( !control )
		return;
	mCanMeter = control->canMonitorPeak;
	const bool readable = control->volume.access != Access::Unavailable;
	const bool writable = control->volume.access == Access::Writable;
	const auto level = mView.mController.volume( mId, *control );
	mVolume->setVisible( readable );
	mVolume->setEnabled( writable );
	const auto limit = mView.mController.volumeLimit( control->volume );
	if ( !mVolumeDrag && !mVolume->isDragging() ) {
		mVolume->setMaxValue( std::max( limit, level ) );
		mVolume->setValue( level, false );
		mValue->setText( !readable ? String() : percent( level ) );
	}
	mVolume->setTooltipText( level > 1.f
								 ? mView.mStrings.getString( "amplified", "Amplified above 100%" )
								 : mView.mStrings.getString( "volume", "Volume" ) );
	mMute->setVisible( control->muted.has_value() );
	mMute->setEnabled( control->muteAccess == Access::Writable );
	mMute->setText( mView.mController.muted( mId, *control )
						? mView.mStrings.getString( "unmute", "Unmute" )
						: mView.mStrings.getString( "mute", "Mute" ) );
	mExpand->setVisible( readable && mView.mPage != Page::Compact );
	if ( mExpanded )
		channels();
}

void MixerView::Row::channels() {
	mChannels->setVisible( mExpanded );
	if ( !mExpanded )
		return;
	// Fetch the live layout when expanding. Until then, the snapshot owns channel data.
	const auto& state = mView.mController.state();
	const auto* endpoint = state.endpoint( mId );
	const auto* stream = state.stream( mId );
	if ( !endpoint && !stream )
		return;
	const auto& volume = endpoint ? endpoint->control.volume : stream->control.volume;
	const bool balance = volume.balance.has_value();
	bool changed = mChannelNames.size() != volume.channels.size() || bool( mBalance ) != balance;
	for ( size_t i = 0; !changed && i < volume.channels.size(); ++i )
		changed = mChannelNames[i] != volume.channels[i].position;
	const auto create = [this]( const String& label ) {
		auto* row = UILinearLayout::NewHorizontal();
		row->setParent( mChannels );
		row->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
		auto* text = UITextView::New();
		text->setText( label );
		text->setParent( row );
		text->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
		text->setLayoutMarginRight( 12 );
		auto* slider = MixerSlider::New();
		slider->setParent( row );
		slider->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		slider->setSize( 0, 28 );
		slider->setLayoutWeight( 1 );
		slider->setClickStep( .01f );
		slider->setAccessibilityLabel( mName->getText() + " · " + label );
		return slider;
	};
	if ( changed ) {
		mChannels->closeAllChildren();
		mChannelNames.clear();
		mChannelSliders.clear();
		mChannelValues.resize( volume.channels.size() );
		mBalance = nullptr;
		if ( balance ) {
			mBalance = create( mView.mStrings.getString( "balance", "Balance" ) );
			mBalance->setMinValue( -1.f );
			mBalance->setMaxValue( 1.f );
			mBalance->on( Event::OnValueChange, [this]( const Event* event ) {
				if ( auto* slider = event->getNode()->asType<UISlider>(); !slider->isDragging() )
					mView.mController.audio().setBalance( mId, slider->getValue() );
			} );
			mBalance->getSliderButton()->on( Event::OnDragStop, [this]( const Event* ) {
				mView.mController.audio().setBalance( mId, mBalance->getValue() );
			} );
		}
		for ( size_t i = 0; i < volume.channels.size(); ++i ) {
			const auto& position = volume.channels[i].position;
			mChannelNames.push_back( position );
			auto* slider = create(
				position.empty() ? String( String::toString( static_cast<unsigned>( i + 1 ) ) )
								 : String::fromUtf8( position ) );
			mChannelSliders.push_back( slider );
			const auto send = [this, slider, i] {
				mChannelValues[i] = slider->getValue();
				mView.mController.audio().setChannelVolumes( mId, mChannelValues );
			};
			slider->on( Event::OnValueChange, [slider, send]( const Event* ) {
				if ( !slider->isDragging() )
					send();
			} );
			slider->getSliderButton()->on( Event::OnDragStop, [send]( const Event* ) { send(); } );
		}
	}
	if ( mBalance ) {
		mBalance->setEnabled( volume.access == Access::Writable );
		if ( !mBalance->isDragging() )
			mBalance->setValue( *volume.balance, false );
	}
	for ( size_t i = 0; i < mChannelSliders.size(); ++i ) {
		auto* slider = mChannelSliders[i];
		mChannelValues[i] = volume.channels[i].level;
		slider->setEnabled( volume.access == Access::Writable );
		if ( !slider->isDragging() ) {
			slider->setMaxValue(
				std::max( mView.mController.volumeLimit( volume ), mChannelValues[i] ) );
			slider->setValue( mChannelValues[i], false );
		}
	}
}

UIPopUpMenu* MixerView::Row::newMenu() {
	auto scene = mView.mScene.makeCurrent();
	return UIPopUpMenu::New();
}

void MixerView::Row::select() {
	const auto& state = mView.mController.state();
	auto* menu = newMenu();
	auto* audio = &mView.mController.audio();
	const auto id = mId;
	if ( const auto* endpoint = state.endpoint( id ) ) {
		for ( const auto& choice : endpoint->ports ) {
			auto* item = menu->addRadioButton( String::fromUtf8( choice.description ),
											   choice.key == endpoint->activePort );
			item->setEnabled( choice.availability != Availability::Unavailable );
			menu->on( Event::OnItemClicked,
					  [item, audio, id, key = choice.key]( const Event* event ) {
						  if ( event->getNode() == item )
							  audio->setActivePort( id, key );
					  } );
		}
	} else if ( const auto* card = state.card( id ) ) {
		for ( const auto& choice : card->profiles ) {
			auto* item = menu->addRadioButton( String::fromUtf8( choice.description ),
											   choice.key == card->activeProfile );
			item->setEnabled( choice.availability != Availability::Unavailable );
			menu->on( Event::OnItemClicked,
					  [item, audio, id, key = choice.key]( const Event* event ) {
						  if ( event->getNode() == item )
							  audio->setCardProfile( id, key );
					  } );
		}
	} else if ( const auto* stream = state.stream( id ) ) {
		for ( const auto& value : state.endpoints ) {
			if ( value.direction != stream->direction ||
				 ( value.monitor && !mView.mMonitors && value.id != stream->endpoint ) )
				continue;
			auto* item = menu->addRadioButton( String::fromUtf8( name( value ) ),
											   value.id == stream->endpoint );
			menu->on( Event::OnItemClicked, [item, audio, id, to = value.id]( const Event* event ) {
				if ( event->getNode() == item )
					audio->moveStream( id, to );
			} );
		}
	}
	if ( menu->getCount() )
		mView.showMenu( menu, mChoice );
	else
		menu->close();
}

void MixerView::Row::selectDefault() {
	auto* audio = &mView.mController.audio();
	if ( !mSelectableDefault ) {
		audio->setDefaultEndpoint( mId );
		return;
	}
	const auto& state = mView.mController.state();
	if ( const auto* endpoint = state.endpoint( mId ) ) {
		auto* menu = newMenu();
		for ( const auto& value : state.endpoints ) {
			if ( value.direction != endpoint->direction ||
				 ( value.monitor && !mView.mMonitors && value.id != mId ) )
				continue;
			auto* item = menu->addRadioButton( String::fromUtf8( name( value ) ), value.id == mId );
			menu->on( Event::OnItemClicked, [item, audio, to = value.id]( const Event* event ) {
				if ( event->getNode() == item )
					audio->setDefaultEndpoint( to );
			} );
		}
		mView.showMenu( menu, mDefault );
	}
}

void MixerView::Row::monitor( bool active ) {
	active &= mCanMeter;
	if ( active && !mSubscription ) {
		mMeterFailed = false;
		mSubscription = mView.mController.audio().monitorPeak( mId );
	} else if ( !active && mSubscription ) {
		mSubscription = {};
		mPeak->setProgress( 0 );
	}
	mPeak->setVisible( mView.mMeters && mCanMeter );
	if ( !mMeterFailed )
		mPeak->setTooltipText( mView.mStrings.getString( "peak", "Signal peak" ) );
}

void MixerView::Row::sample( const AudioMeterSample& sample ) {
	if ( !mSubscription )
		return;
	mPeak->setProgress( sample.state == MeterState::Active ? sample.peak * 100.f : 0.f );
	if ( sample.state == MeterState::Unavailable && !mMeterFailed ) {
		mMeterFailed = true;
		mPeak->setTooltipText(
			mView.mStrings.getString( "peak_unavailable", "Peak meter unavailable" ) );
	} else if ( sample.state == MeterState::Active && mMeterFailed ) {
		mMeterFailed = false;
		mPeak->setTooltipText( mView.mStrings.getString( "peak", "Signal peak" ) );
	}
}

MixerView::MixerView( UISceneNode& scene, MixerController& controller,
					  const System::Translator& strings, UISystemIconTheme* icons, Page page ) :
	mScene( scene ),
	mController( controller ),
	mStrings( strings ),
	mIcons( icons ),
	mPage( page ) {
	mScroll = scene
				  .loadLayoutFromString( R"xml(
		<ScrollView lw="mp" lh="mp" hscrollbar_mode="always-off">
			<vbox id="content" lw="mp" lh="wc">
				<TextView id="empty" class="mixer-empty" lw="mp" lh="wc" />
			</vbox>
		</ScrollView>
	)xml" )
				  ->asType<UIScrollView>();
	mContent = mScroll->querySelector<UILinearLayout>( "#content" );
	mEmpty = mScroll->querySelector<UITextView>( "#empty" );
	mScroll->on( Event::OnSizeChange, [this]( const Event* ) { updateMeters(); } );
	mContent->on( Event::OnPositionChange, [this]( const Event* ) {
		dismissMenu();
		updateMeters();
	} );
	mContent->on( Event::OnLayoutUpdate, [this]( const Event* ) { updateMeters(); } );
}

MixerView::~MixerView() {
	dismissMenu();
	mActive = false;
	for ( auto& [id, row] : mRows )
		row->monitor( false );
}

void MixerView::showMenu( UIPopUpMenu* menu, UIPushButton* button ) {
	dismissMenu();
	mMenu = menu;
	mMenuClosed = menu->connect( Event::OnClose, [this]( const Event* ) { mMenu = nullptr; } );
	menu->setCloseOnHide( true );
	menu->setOwnerNode( button );
	auto position = button->getScreenPos();
	UIMenu::findBestMenuPos( position, menu, nullptr, nullptr, button );
	menu->getParent()->worldToNode( position );
	menu->setPosition( position );
	menu->show();
}

void MixerView::dismissMenu() {
	if ( auto* menu = std::exchange( mMenu, nullptr ) ) {
		mMenuClosed.disconnect();
		menu->setVisible( false );
		menu->setEnabled( false );
		menu->close();
	}
}

void MixerView::updateMeters() {
	const auto top = mScroll->getScreenPos().y;
	const auto bottom = top + mScroll->getPixelsSize().getHeight();
	for ( auto& [id, row] : mRows ) {
		const auto y = row->getScreenPos().y;
		row->monitor( mActive && mMeters && y < bottom &&
					  y + row->getPixelsSize().getHeight() > top );
	}
}

void MixerView::update( bool active, bool meters, bool monitors ) {
	mActive = active;
	mMeters = meters;
	mMonitors = monitors;
	if ( !active ) {
		dismissMenu();
		updateMeters();
		return;
	}

	const auto& state = mController.state();
	std::vector<AudioObjectId> visible;
	auto scene = mScene.makeCurrent();
	auto append = [&]( const auto& object, auto... args ) {
		auto [it, inserted] = mRows.try_emplace( object.id, nullptr );
		if ( inserted )
			it->second = new Row( *this, object.id );
		it->second->display( object, args... );
		visible.push_back( object.id );
	};
	const bool compact = mPage == Page::Compact;
	if ( compact || mPage == Page::Playback ) {
		if ( const auto* output = state.endpoint( state.defaultPlayback ) )
			append( *output, compact );
		if ( const auto* input = state.endpoint( state.defaultCapture ) )
			append( *input, compact );
	}
	if ( compact || mPage == Page::Playback || mPage == Page::Recording ) {
		static const auto ownProcess = std::to_string( System::Sys::getProcessID() );
		const auto direction = mPage == Page::Recording ? Direction::Capture : Direction::Playback;
		std::vector<const AudioStream*> streams;
		for ( const auto& stream : state.streams ) {
			// Feedback playback is transient and should not create a mixer row for eemix.
			if ( stream.metadata.processId == ownProcess )
				continue;
			const auto* endpoint = state.endpoint( stream.endpoint );
			if ( stream.direction == direction && ( direction != Direction::Capture || monitors ||
													!endpoint || !endpoint->monitor ) )
				streams.push_back( &stream );
		}
		std::ranges::sort( streams, {}, []( const auto* value ) {
			return std::pair( name( *value ), value->id );
		} );
		for ( const auto* stream : streams )
			append( *stream );
	}
	if ( mPage == Page::Outputs || mPage == Page::Inputs ) {
		const auto direction = mPage == Page::Outputs ? Direction::Playback : Direction::Capture;
		std::vector<const AudioEndpoint*> endpoints;
		for ( const auto& endpoint : state.endpoints ) {
			if ( endpoint.direction == direction && ( monitors || !endpoint.monitor ) )
				endpoints.push_back( &endpoint );
		}
		std::ranges::sort( endpoints, {}, []( const auto* value ) {
			return std::pair( name( *value ), value->id );
		} );
		for ( const auto* endpoint : endpoints )
			append( *endpoint, false );
	}
	if ( mPage == Page::Cards ) {
		std::vector<const AudioCard*> cards;
		for ( const auto& card : state.cards )
			cards.push_back( &card );
		std::ranges::sort(
			cards, {}, []( const auto* value ) { return std::pair( name( *value ), value->id ); } );
		for ( const auto* card : cards )
			append( *card );
	}
	for ( auto it = mRows.begin(); it != mRows.end(); ) {
		if ( std::ranges::find( visible, it->first ) != visible.end() ) {
			++it;
			continue;
		}
		if ( mMenu && mMenu->getOwnerNode() && it->second->isParentOf( mMenu->getOwnerNode() ) )
			dismissMenu();
		it->second->monitor( false );
		it->second->setVisible( false );
		it->second->setEnabled( false );
		it->second->close();
		it = mRows.erase( it );
	}
	// Reorder only if topology or labels changed. Keep individual widgets and their focus.
	Node* sibling = mEmpty->getNextNode();
	for ( unsigned i = 0; i < visible.size(); ++i ) {
		auto* row = mRows.at( visible[i] );
		if ( row != sibling )
			row->toPosition( i + 1 );
		sibling = row->getNextNode();
	}
	mEmpty->setVisible( visible.empty() );
	if ( visible.empty() ) {
		const char* empty = mPage == Page::Cards	   ? "No configurable sound cards"
							: mPage == Page::Outputs   ? "No output devices"
							: mPage == Page::Inputs	   ? "No input devices"
							: mPage == Page::Recording ? "No applications recording"
													   : "No applications playing";
		mEmpty->setText( state.connection == Connection::Ready
							 ? mStrings.getString( empty, empty )
							 : mStrings.getString( "no_server", "Waiting for the audio server" ) );
	}
	updateMeters();
}

void MixerView::meter( const AudioMeterSample& sample ) {
	if ( mActive ) {
		if ( auto it = mRows.find( sample.target ); it != mRows.end() )
			it->second->sample( sample );
	}
}

} // namespace EEMix
