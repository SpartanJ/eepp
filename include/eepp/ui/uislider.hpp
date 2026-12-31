#ifndef EE_UIUISlider_HPP
#define EE_UIUISlider_HPP

#include <eepp/ui/uiwidget.hpp>

namespace EE { namespace UI {

class EE_API UISlider : public UIWidget {
  public:
	static UISlider* New();

	static UISlider* NewWithTag( const std::string& tag, const UIOrientation& orientation );

	static UISlider* NewVertical();

	static UISlider* NewHorizontal();

	static UISlider* NewVerticalWithTag( const std::string& tag );

	static UISlider* NewHorizontalWithTag( const std::string& tag );

	virtual ~UISlider();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	virtual void setValue( Float val, bool emitEvent = true );

	const Float& getValue() const;

	virtual void setMinValue( const Float& minVal );

	const Float& getMinValue() const;

	virtual void setMaxValue( const Float& maxVal );

	const Float& getMaxValue() const;

	virtual void setClickStep( const Float& step );

	const Float& getClickStep() const;

	bool isVertical() const;

	UIWidget* getBackSlider() const;

	UIWidget* getSliderButton() const;

	void adjustChildren();

	void manageClick( const Uint32& flags );

	UIOrientation getOrientation() const;

	UISlider* setOrientation( const UIOrientation& orientation, std::string childrenBaseTag = "" );

	bool getAllowHalfSliderOut() const;

	void setAllowHalfSliderOut( bool allowHalfSliderOut );

	bool getExpandBackground() const;

	void setExpandBackground( bool expandBackground );

	Float getPageStep() const;

	void setPageStep( const Float& pageStep );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	Sizef getMinimumSize();

	bool isDragging() const;

  protected:
	friend class UIScrollBar;

	UIOrientation mOrientation;
	bool mAllowHalfSliderOut : 1;
	bool mExpandBackground : 1;
	bool mUpdating : 1;
	bool mOnPosChange : 1;
	UIWidget* mBackSlider;
	UIWidget* mSlider;
	// The part of the track from its start to the thumb, over the track. Scroll bars have none.
	UIWidget* mFill{ nullptr };
	Float mMinValue;
	Float mMaxValue;
	Float mValue;
	Float mClickStep;
	Float mPageStep;
	Uint32 mLastTickMove;

	UISlider( const std::string& tag, const UIOrientation& orientation = UIOrientation::Horizontal,
			  bool hasFill = true );

	virtual void onAutoSize();

	virtual void onSizeChange();

	virtual void onPaddingChange();

	void fitThicknessToParts( Float trackThickness );

	// The minimum thickness fitThicknessToParts() last set, and one set by anyone else since,
	// which is kept as a floor.
	Float mFittedThickness{ 0 };
	Float mOwnMinThickness{ 0 };

	virtual Uint32 onMouseDown( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseWheel( const Vector2f& offset, bool flipped );

	void fixSliderPos();

	void adjustSliderPos();

	void adjustFill();

	virtual Uint32 onKeyDown( const KeyEvent& Event );

	virtual void onAlphaChange();

	virtual Uint32 onMessage( const NodeMessage* Msg );
};

}} // namespace EE::UI

#endif
