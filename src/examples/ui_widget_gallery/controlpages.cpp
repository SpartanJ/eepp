#include "controlpages.hpp"
#include "gallery.hpp"
#include <eepp/graphics/textureatlasloader.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/mouseevent.hpp>
#include <eepp/system/time.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/uicalendar.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uicombobox.hpp>
#include <eepp/ui/uidatetimeedit.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uidropdownmodellist.hpp>
#include <eepp/ui/uiloader.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiradiobutton.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uitoggleswitch.hpp>
#include <eepp/ui/uiwidget.hpp>

using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::System;

namespace {

std::vector<GalleryPage> buttonPages() {
	return {
		{ "PushButton", "A clickable button with optional icon. Each click is reported to the log.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow">
					<PushButton id="push" text="Push me" />
					<PushButton text="Save" icon="document-save" />
					<PushButton icon="search" tooltip="An icon-only button" />
					<PushButton text="Disabled" enabled="false" />
				</hbox>
				<hbox class="demo-hrow">
					<PushButton text="Wide button" layout_width="240dp" />
					<PushButton text="Tall" layout_height="48dp" />
				</hbox>
				<TextView id="clicks" text="Clicked 0 times" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* clicks = preview->find<UITextView>( "clicks" );
			  preview->find<UIPushButton>( "push" )->onClick(
				  [clicks, &gallery, count = 0]( const MouseEvent* ) mutable {
					  clicks->setText( String::format( "Clicked %d times", ++count ) );
					  gallery.log( String::format( "PushButton clicked (%d)", count ) );
				  } );
		  } },
		{ "SimpleButton",
		  "A button with only a text. It's a single widget, cheaper than a PushButton when many of "
		  "them are needed.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow">
					<SimpleButton id="simple" text="Push me" />
					<SimpleButton class="primary" text="Primary" />
					<SimpleButton text="Disabled" enabled="false" />
					<SimpleButton text="Wide button" layout_width="240dp" />
				</hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  preview->find( "simple" )->onClick( [&gallery]( const MouseEvent* ) {
				  gallery.log( "SimpleButton clicked" );
			  } );
		  } },
		{ "SelectButton",
		  "A button that keeps a selected state, useful for toggles and segmented "
		  "controls.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow">
					<SelectButton text="Bold" select-on-click="true" />
					<SelectButton text="Italic" select-on-click="true" />
					<SelectButton text="Underline" select-on-click="true" selected="true" />
				</hbox>
				<hbox class="demo-hrow">
					<SelectButton text="Wrap" icon="text-wrap" select-on-click="true" />
					<SelectButton icon="match-case" select-on-click="true" tooltip="Match case" />
				</hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "SelectButton" ) ) {
				  widget->on( Event::OnSelectionChanged, [&gallery]( const Event* event ) {
					  auto* button = event->getNode()->asType<UISelectButton>();
					  gallery.log( String::format(
						  "SelectButton \"%s\" %s", button->getText().toUtf8().c_str(),
						  button->isSelected() ? "selected" : "unselected" ) );
				  } );
			  }
		  } },
		{ "CheckBox", "A two-state check box.",
		  R"xml(
			<vbox layout_width="match_parent">
				<CheckBox class="demo-row" text="Enable notifications" checked="true" />
				<CheckBox class="demo-row" text="Send anonymous statistics" />
				<CheckBox class="demo-row" text="Disabled and checked" checked="true" enabled="false" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "CheckBox" ) ) {
				  widget->on( Event::OnValueChange, [&gallery]( const Event* event ) {
					  auto* box = event->getNode()->asType<UICheckBox>();
					  gallery.log( String::format( "CheckBox \"%s\": %s",
												   box->getText().toUtf8().c_str(),
												   box->isChecked() ? "checked" : "unchecked" ) );
				  } );
			  }
		  } },
		{ "ToggleSwitch", "A check box drawn as a switch, for settings that apply at once.",
		  R"xml(
			<vbox layout_width="match_parent">
				<ToggleSwitch class="demo-row" text="Wi-Fi" checked="true" />
				<ToggleSwitch class="demo-row" text="Bluetooth" />
				<ToggleSwitch class="demo-row" text="Disabled and on" checked="true" enabled="false" />
				<ToggleSwitch class="demo-row" text="Disabled and off" enabled="false" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "ToggleSwitch" ) ) {
				  widget->on( Event::OnValueChange, [&gallery]( const Event* event ) {
					  auto* toggle = event->getNode()->asType<UIToggleSwitch>();
					  gallery.log( String::format( "ToggleSwitch \"%s\": %s",
												   toggle->getText().toUtf8().c_str(),
												   toggle->isChecked() ? "on" : "off" ) );
				  } );
			  }
		  } },
		{ "RadioButton",
		  "Mutually exclusive options. Radio buttons that share a parent form one group.",
		  R"xml(
			<hbox layout_width="match_parent">
				<vbox margin-right="32dp">
					<TextView class="demo-label" text="Renderer" />
					<RadioButton class="demo-row" text="OpenGL" selected="true" />
					<RadioButton class="demo-row" text="Vulkan" />
					<RadioButton class="demo-row" text="Metal" enabled="false" />
				</vbox>
				<vbox>
					<TextView class="demo-label" text="Quality" />
					<RadioButton class="demo-row" text="Low" />
					<RadioButton class="demo-row" text="Medium" />
					<RadioButton class="demo-row" text="High" selected="true" />
				</vbox>
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "RadioButton" ) ) {
				  widget->on( Event::OnValueChange, [&gallery]( const Event* event ) {
					  auto* radio = event->getNode()->asType<UIRadioButton>();
					  if ( radio->isActive() )
						  gallery.log( "RadioButton selected: " + radio->getText() );
				  } );
			  }
		  } },
		{ "Anchor", "A text link. Activating it opens the URL with the system handler.",
		  R"xml(
			<vbox layout_width="match_parent">
				<Anchor class="demo-row" text="eepp on GitHub" href="https://github.com/SpartanJ/eepp" />
				<Anchor class="demo-row" text="ecode on GitHub" href="https://github.com/SpartanJ/ecode" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "Anchor" ) ) {
				  widget->onClick( [&gallery]( const MouseEvent* event ) {
					  gallery.log( "Anchor activated: " +
								   String( event->getNode()->asType<UIAnchor>()->getHref() ) );
				  } );
			  }
		  } },
		{ "Tooltip",
		  "Any widget can show a tooltip through the tooltip attribute.",
		  R"xml(
			<hbox class="demo-hrow">
				<PushButton text="Hover me" tooltip="A plain tooltip" />
				<TextView text="Or this text" tooltip="Tooltips work on every widget" />
				<PushButton icon="help" tooltip="Help&#10;Tooltips can span&#10;several lines" />
			</hbox>
		  )xml",
		  {} },
	};
}

std::vector<GalleryPage> textPages() {
	return {
		{ "TextView",
		  "Read-only text with font, alignment, wrapping and selection options.",
		  R"xml(
			<vbox layout_width="match_parent">
				<TextView class="demo-row" text="Regular text" />
				<TextView class="demo-row" text="Large bold text" font-size="20dp" font-style="bold" />
				<TextView class="demo-row" text="Italic and underlined" font-style="italic" text-decoration="underline" />
				<TextView class="demo-row" text="Selectable text: drag over me to select" text-selection="true" />
				<TextView class="demo-row" text="Monospace text" font-family="monospace" />
				<TextView class="demo-row" layout_width="320dp" word-wrap="true"
						  text="Word wrapped text flows onto several lines once it reaches the width of its widget, which is fixed to 320dp here." />
				<TextView class="demo-row" layout_width="320dp" text-align="center" text="Centered text" />
			</vbox>
		  )xml",
		  {} },
		{ "TextInput", "A single line text field.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow"><TextView class="demo-label" text="Plain" /><TextInput id="plain" layout_width="240dp" text="Edit me" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="With hint" /><TextInput layout_width="240dp" hint="Type something" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Password" /><TextInput layout_width="240dp" input-mode="password" text="secret" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Numeric" /><TextInput layout_width="240dp" numeric="true" allow-float="true" hint="Only numbers" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Max 8 characters" /><TextInput layout_width="240dp" max-length="8" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Read-only" /><TextInput layout_width="240dp" allow-editing="false" text="Cannot be edited" /></hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* input = preview->find<UITextInput>( "plain" );
			  input->on( Event::OnPressEnter, [&gallery, input]( const Event* ) {
				  gallery.log( "TextInput submitted: " + input->getText() );
			  } );
		  } },
		{ "TextEdit",
		  "A multi-line plain text editor.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<TextEdit layout_width="match_parent" layout_height="0dp" layout_weight="1" word-wrap="true"
						  text="TextEdit is a multi-line text editor.&#10;&#10;It supports selection, undo and redo, clipboard operations and optional word wrapping. Long lines wrap at the widget border when word-wrap is enabled." />
				<TextEdit layout_width="match_parent" layout_height="80dp" margin-top="8dp" hint="An empty TextEdit shows its hint" />
			</vbox>
		  )xml",
		  {} },
	};
}

std::vector<GalleryPage> rangePages() {
	return {
		{ "Slider", "Selects a value within a range. Dragging the first slider updates the label.",
		  R"xml(
			<hbox layout_width="match_parent">
				<vbox layout_width="0dp" layout_weight="1">
					<Slider orientation="horizontal" id="slider" class="demo-row" layout_width="match_parent" min-value="0" max-value="100" value="40" />
					<TextView id="value" class="demo-row" text="Value: 40" />
					<Slider orientation="horizontal" class="demo-row" layout_width="match_parent" half-slider="true" value="0.7" />
					<Slider orientation="horizontal" class="demo-row" layout_width="match_parent" value="0.3" enabled="false" />
				</vbox>
				<Slider orientation="vertical" layout_height="160dp" margin-left="24dp" value="0.5" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* label = preview->find<UITextView>( "value" );
			  preview->find<UISlider>( "slider" )
				  ->on( Event::OnValueChange, [label, &gallery]( const Event* event ) {
					  const int value =
						  static_cast<int>( event->getNode()->asType<UISlider>()->getValue() );
					  label->setText( String::format( "Value: %d", value ) );
					  gallery.log( String::format( "Slider value: %d", value ) );
				  } );
		  } },
		{ "SpinBox", "A numeric field with step buttons.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow"><TextView class="demo-label" text="Integer 0 to 10" /><SpinBox id="integer" layout_width="120dp" min-value="0" max-value="10" value="5" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Float, step 0.25" /><SpinBox id="float" layout_width="120dp" allow-float="true" click-step="0.25" value="1.5" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Disabled" /><SpinBox layout_width="120dp" value="3" enabled="false" /></hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "SpinBox" ) ) {
				  widget->on( Event::OnValueChange, [&gallery]( const Event* event ) {
					  auto* spinBox = event->getNode()->asType<UISpinBox>();
					  gallery.log( String::format( "SpinBox %s: %g", spinBox->getId().c_str(),
												   spinBox->getValue() ) );
				  } );
			  }
		  } },
		{ "ScrollBar", "Standalone scroll bars, as used by every scrollable widget.",
		  R"xml(
			<hbox layout_width="match_parent">
				<vbox layout_width="0dp" layout_weight="1">
					<TextView class="demo-label" text="Theme default (no buttons)" />
					<ScrollBar id="scrollbar" class="demo-row" orientation="horizontal" layout_width="match_parent" />
					<TextView class="demo-label" text="With step buttons" />
					<ScrollBar class="demo-row" orientation="horizontal" layout_width="match_parent" scrollbar-style="two-buttons" />
				</vbox>
				<ScrollBar orientation="vertical" layout_height="160dp" margin-left="24dp" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  preview->find<UIScrollBar>( "scrollbar" )
				  ->on( Event::OnValueChange, [&gallery]( const Event* event ) {
					  gallery.log(
						  String::format( "ScrollBar value: %.2f",
										  event->getNode()->asType<UIScrollBar>()->getValue() ) );
				  } );
		  } },
		{ "ProgressBar", "Shows the progress of an operation. The slider drives the first bar.",
		  R"xml(
			<vbox layout_width="match_parent">
				<ProgressBar id="progress" class="demo-row" layout_width="match_parent" progress="30" display-percent="true" />
				<Slider orientation="horizontal" id="driver" class="demo-row" layout_width="match_parent" min-value="0" max-value="100" value="30" />
				<ProgressBar id="animated" class="demo-row" layout_width="match_parent" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* progress = preview->find<UIProgressBar>( "progress" );
			  preview->find<UISlider>( "driver" )
				  ->on( Event::OnValueChange, [progress]( const Event* event ) {
					  progress->setProgress( event->getNode()->asType<UISlider>()->getValue() );
				  } );
			  auto* animated = preview->find<UIProgressBar>( "animated" );
			  animated->setInterval(
				  [animated] {
					  Float next = animated->getProgress() + 1;
					  animated->setProgress( next > animated->getTotalSteps() ? 0 : next );
				  },
				  Milliseconds( 50 ) );
		  } },
		{ "Loader", "A circular activity indicator, indeterminate or showing progress.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow">
					<Loader layout_width="64dp" layout_height="64dp" indeterminate="true" outline-thickness="4dp" />
					<Loader id="loader" layout_width="64dp" layout_height="64dp" indeterminate="false" max-progress="100" progress="25" outline-thickness="6dp" margin-left="24dp" />
				</hbox>
				<Slider orientation="horizontal" id="driver" class="demo-row" layout_width="240dp" min-value="0" max-value="100" value="25" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* loader = preview->find<UILoader>( "loader" );
			  preview->find<UISlider>( "driver" )
				  ->on( Event::OnValueChange, [loader]( const Event* event ) {
					  loader->setProgress( event->getNode()->asType<UISlider>()->getValue() );
				  } );
		  } },
	};
}

std::vector<GalleryPage> selectionPages() {
	return {
		{ "DropDownList", "Picks one item from a fixed list.",
		  R"xml(
			<vbox layout_width="match_parent">
				<DropDownList id="list" class="demo-row" layout_width="240dp" selected-index="0">
					<item>Linux</item>
					<item>macOS</item>
					<item>Windows</item>
					<item>FreeBSD</item>
					<item>Haiku</item>
					<item>Android</item>
					<item>iOS</item>
					<item>Emscripten</item>
				</DropDownList>
				<DropDownList class="demo-row" layout_width="240dp" selected-index="1" enabled="false">
					<item>Disabled</item>
					<item>Disabled list</item>
				</DropDownList>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* list = preview->find<UIDropDownList>( "list" );
			  list->on( Event::OnItemSelected, [list, &gallery]( const Event* ) {
				  gallery.log( "DropDownList selected: " +
							   list->getListBox()->getItemSelectedText() );
			  } );
		  } },
		{ "ComboBox", "An editable text field with a list of suggestions.",
		  R"xml(
			<vbox layout_width="match_parent">
				<ComboBox id="combo" class="demo-row" layout_width="240dp" text="Medium">
					<item>Small</item>
					<item>Medium</item>
					<item>Large</item>
					<item>Extra large</item>
				</ComboBox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* combo = preview->find<UIComboBox>( "combo" );
			  combo->on( Event::OnItemSelected, [combo, &gallery]( const Event* ) {
				  gallery.log( "ComboBox selected: " + combo->getText() );
			  } );
		  } },
		{ "DropDownModelList", "A drop-down list whose items come from a model.",
		  R"xml(
			<vbox layout_width="match_parent">
				<DropDownModelList id="dropdown" class="demo-row" layout_width="240dp" max-visible-items="5" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* dropDown = preview->find<UIDropDownModelList>( "dropdown" );
			  dropDown->setModel( Models::ItemListOwnerModel<std::string>::create(
				  { "OpenGL", "Vulkan", "Direct3D 11", "Direct3D 12", "Metal", "WebGL",
					"Software" } ) );
			  dropDown->on( Event::OnItemSelected, [dropDown, &gallery]( const Event* ) {
				  auto index = dropDown->getListView()->getSelection().first();
				  if ( index.isValid() ) {
					  gallery.log( "DropDownModelList selected: " +
								   dropDown->getListView()->getModel()->data( index ).toString() );
				  }
			  } );
		  } },
		{ "ListBox", "A simple list of text items.",
		  R"xml(
			<vbox layout_width="match_parent">
				<ListBox id="list" layout_width="240dp" layout_height="180dp">
					<item>Apples</item>
					<item>Bananas</item>
					<item>Cherries</item>
					<item>Dates</item>
					<item>Elderberries</item>
					<item>Figs</item>
					<item>Grapes</item>
					<item>Honeydew</item>
					<item>Kiwis</item>
					<item>Lemons</item>
				</ListBox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* list = preview->find<UIListBox>( "list" );
			  list->on( Event::OnItemSelected, [list, &gallery]( const Event* ) {
				  gallery.log( "ListBox selected: " + list->getItemSelectedText() );
			  } );
		  } },
	};
}

void logDateTimeChanges( UIWidget* preview, Gallery& gallery ) {
	for ( auto* widget : preview->querySelectorAll( "DateTimeEdit, DatePicker, TimePicker, "
													"DateTimePicker" ) ) {
		widget->on( Event::OnValueChange, [&gallery]( const Event* event ) {
			auto* edit = event->getNode()->asType<UIDateTimeEdit>();
			gallery.log( String::format( "%s value: %s", edit->getElementTag().c_str(),
										 edit->getSerializedValue().c_str() ) );
		} );
	}
}

std::vector<GalleryPage> dateTimePages() {
	return {
		{ "DateTimeEdit", "A segmented editor for dates and times, without a popup.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow"><TextView class="demo-label" text="Date" /><DateTimeEdit layout_width="220dp" date-time-mode="date" value="2026-12-02" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Time with seconds" /><DateTimeEdit layout_width="220dp" date-time-mode="time" show-seconds="true" value="18:45:30" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Date and time" /><DateTimeEdit layout_width="220dp" date-time-mode="datetime" value="2026-12-02T18:45:00" /></hbox>
			</vbox>
		  )xml",
		  logDateTimeChanges },
		{ "Calendar", "A month view for picking a date.",
		  R"xml(
			<hbox layout_width="match_parent">
				<Calendar id="calendar" value="2026-12-02" />
				<Calendar margin-left="16dp" value="2026-12-15" min-date="2026-12-05" max-date="2026-12-24" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  for ( auto* widget : preview->querySelectorAll( "Calendar" ) ) {
				  widget->on( Event::OnValueChange, [&gallery]( const Event* event ) {
					  const auto& date = event->getNode()->asType<UICalendar>()->getSelectedDate();
					  if ( date ) {
						  gallery.log( String::format( "Calendar date: %04d-%02d-%02d", date->year,
													   date->month, date->day ) );
					  }
				  } );
			  }
		  } },
		{ "DatePicker", "A date field with a calendar popup.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow"><TextView class="demo-label" text="Date" /><DatePicker layout_width="220dp" value="2026-12-02" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Empty" /><DatePicker layout_width="220dp" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="December only" /><DatePicker layout_width="220dp" min-date="2026-12-01" max-date="2026-12-31" value="2026-12-02" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="Disabled" /><DatePicker layout_width="220dp" value="2026-12-02" enabled="false" /></hbox>
			</vbox>
		  )xml",
		  logDateTimeChanges },
		{ "TimePicker", "A time field.",
		  R"xml(
			<vbox layout_width="match_parent">
				<hbox class="demo-hrow"><TextView class="demo-label" text="24 hours" /><TimePicker layout_width="220dp" hour-cycle="24" value="20:30:00" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="12 hours" /><TimePicker layout_width="220dp" hour-cycle="12" value="08:15:00" /></hbox>
				<hbox class="demo-hrow"><TextView class="demo-label" text="15 minute steps" /><TimePicker layout_width="220dp" minute-step="15" value="09:00:00" /></hbox>
			</vbox>
		  )xml",
		  logDateTimeChanges },
		{ "DateTimePicker", "A date and time field with a combined calendar and time popup.",
		  R"xml(
			<vbox layout_width="match_parent">
				<DateTimePicker class="demo-row" layout_width="260dp" value="2026-12-02T18:45:00" />
			</vbox>
		  )xml",
		  logDateTimeChanges },
	};
}

std::vector<GalleryPage> imagePages() {
	return {
		{ "Image",
		  "Displays an image or an icon, with several scale types.",
		  R"xml(
			<hbox layout_width="match_parent">
				<vbox margin-right="16dp">
					<TextView class="demo-label" text="fit-inside" />
					<Image src="file://assets/icon/ee.png" layout_width="96dp" layout_height="96dp" scale-type="fit-inside" />
				</vbox>
				<vbox margin-right="16dp">
					<TextView class="demo-label" text="expand" />
					<Image src="file://assets/icon/ee.png" layout_width="160dp" layout_height="96dp" scale-type="expand" />
				</vbox>
				<vbox margin-right="16dp">
					<TextView class="demo-label" text="Icons" />
					<hbox>
						<Image icon="folder" layout_width="32dp" layout_height="32dp" margin-right="8dp" />
						<Image icon="settings" layout_width="32dp" layout_height="32dp" margin-right="8dp" />
						<Image icon="terminal" layout_width="32dp" layout_height="32dp" margin-right="8dp" />
					</hbox>
				</vbox>
			</hbox>
		  )xml",
		  {} },
		{ "Svg",
		  "Renders inline SVG markup, rasterized at the current pixel density.",
		  R"xml(
			<hbox layout_width="match_parent">
				<svg layout_width="128dp" layout_height="128dp" viewBox="0 0 100 100">
					<circle cx="50" cy="50" r="45" fill="#3daee9" />
					<rect x="30" y="30" width="40" height="40" fill="#ffffff" transform="rotate(45 50 50)" />
				</svg>
				<svg layout_width="128dp" layout_height="128dp" margin-left="16dp" viewBox="0 0 24 24">
					<path fill="#f67400" d="M12 2L15 9H22L16.5 13.5L18.5 21L12 16.5L5.5 21L7.5 13.5L2 9H9Z" />
				</svg>
			</hbox>
		  )xml",
		  {} },
		{ "Sprite",
		  "An animated sprite. The frames come from the bundled bnb texture atlas.",
		  R"xml(
			<hbox layout_width="match_parent">
				<Sprite src="gn" />
				<Sprite src="bn" margin-left="16dp" />
			</hbox>
		  )xml",
		  {} },
		{ "TextureRegion",
		  "Draws a single region of a texture atlas.",
		  R"xml(
			<hbox layout_width="match_parent">
				<TextureRegion src="bn01" layout_width="96dp" layout_height="96dp" scale-type="fit-inside" />
				<TextureRegion src="gn01" layout_width="96dp" layout_height="96dp" scale-type="fit-inside" margin-left="16dp" />
			</hbox>
		  )xml",
		  {} },
	};
}

} // namespace

void ControlPages::add( Gallery& gallery ) {
	// The Sprite and TextureRegion pages refer to regions of this atlas by name. Loading
	// publishes the atlas to the default resource scope, so the loader can go out of scope.
	TextureAtlasLoader atlasLoader( "assets/atlases/bnb.eta" );

	gallery.addCategory( "Buttons", buttonPages() );
	gallery.addCategory( "Text", textPages() );
	gallery.addCategory( "Range", rangePages() );
	gallery.addCategory( "Selection", selectionPages() );
	gallery.addCategory( "Date & time", dateTimePages() );
	gallery.addCategory( "Images", imagePages() );
}
