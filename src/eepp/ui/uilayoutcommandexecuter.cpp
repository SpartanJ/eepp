#include <eepp/ui/uilayoutcommandexecuter.hpp>

namespace EE { namespace UI {

UIRelativeLayoutCommandExecuter* UIRelativeLayoutCommandExecuter::New() {
	return eeNew( UIRelativeLayoutCommandExecuter, () );
}

UIRelativeLayoutCommandExecuter::UIRelativeLayoutCommandExecuter() :
	LayoutCommandExecuter( "rellayce" ) {}

UIHLinearLayoutCommandExecuter* UIHLinearLayoutCommandExecuter::New() {
	return eeNew( UIHLinearLayoutCommandExecuter, () );
}

UIHLinearLayoutCommandExecuter::UIHLinearLayoutCommandExecuter() :
	LayoutCommandExecuter( "hboxce", UIOrientation::Horizontal ) {}

UIVLinearLayoutCommandExecuter* UIVLinearLayoutCommandExecuter::New() {
	return eeNew( UIVLinearLayoutCommandExecuter, () );
}

UIVLinearLayoutCommandExecuter::UIVLinearLayoutCommandExecuter() :
	LayoutCommandExecuter( "vboxce", UIOrientation::Vertical ) {}

UIScrollViewCommandExecuter* UIScrollViewCommandExecuter::New() {
	return eeNew( UIScrollViewCommandExecuter, () );
}

UIFlowLayoutCommandExecuter* UIFlowLayoutCommandExecuter::New() {
	return eeNew( UIFlowLayoutCommandExecuter, () );
}

UIGridLayoutCommandExecuter* UIGridLayoutCommandExecuter::New() {
	return eeNew( UIGridLayoutCommandExecuter, () );
}

UISplitterCommandExecuter* UISplitterCommandExecuter::New() {
	return eeNew( UISplitterCommandExecuter, () );
}

}} // namespace EE::UI
