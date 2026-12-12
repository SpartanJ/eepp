#ifndef EE_UI_LAYERINITIALVALUE_HPP
#define EE_UI_LAYERINITIALVALUE_HPP

#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <string>

namespace EE { namespace UI {

/** The value a layer property has on a layer nothing declares it for: an untinted layer draws in
 * white, and an HTML element's image repeats. */
inline std::string layerInitialValue( const CSS::PropertyDefinition* definition,
									  const UINodeDrawable* layers ) {
	const CSS::PropertyId id = definition->getPropertyId();
	if ( id == CSS::PropertyId::BackgroundTint || id == CSS::PropertyId::ForegroundTint )
		return "white";
	if ( ( id == CSS::PropertyId::BackgroundRepeat || id == CSS::PropertyId::ForegroundRepeat ) &&
		 layers && layers->getBackgroundMode() == BackgroundMode::Html )
		return "repeat";
	return definition->getDefaultValue();
}

}} // namespace EE::UI

#endif
