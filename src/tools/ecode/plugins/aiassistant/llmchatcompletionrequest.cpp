#include "llmchatcompletionrequest.hpp"

namespace ecode {

LLMChatCompletionRequest::LLMChatCompletionRequest( const std::string& uri, const std::string& auth,
													const LLMPrompt& prompt ) :
	mUrl( uri ),
	mHttp( Http::Pool::getGlobal().get( URI( uri ) ) ),
	mApi( LLMApi::create( mUrl.getPath() ) ) {
	mRequest.setUri( mUrl.getPathEtc() );
	mRequest.setHeader( "Content-Type", "application/json" );
	mApi->authorize( mRequest, auth );
	mRequest.setBody(
		mApi->write( prompt ).dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ) );
	mRequest.setFollowRedirect( true );
	mRequest.setMethod( Http::Request::Method::Post );
	mRequest.setCancelCallback( [this]( const Http&, const Http::Request& ) { onCancel(); } );
	mRequest.setProgressCallback( [this]( const Http&, const Http::Request&, const Http::Response&,
										  const Http::Request::Status& status, size_t, size_t ) {
		if ( mCancel ) {
			onCancel();
			return false;
		}
		mHadProgress = true;
		if ( status == Http::Request::ContentReceived )
			readStream();
		return true;
	} );
}

void LLMChatCompletionRequest::readStream() {
	const auto& stream = mStream.getStream();
	mBuffer += std::string_view{ stream }.substr( mReadBytes );
	mReadBytes = stream.size();
	const auto lastNL = mBuffer.find_last_of( '\n' );
	if ( lastNL == std::string::npos )
		return;
	String::readBySeparator( std::string_view{ mBuffer }.substr( 0, lastNL ),
							 [this]( std::string_view line ) { readLine( line ); } );
	mBuffer.erase( 0, lastNL + 1 );
}

void LLMChatCompletionRequest::readLine( std::string_view line ) {
	// Most APIs send events, and Ollama a JSON object per line.
	static constexpr std::string_view Data = "data:";
	if ( line.substr( 0, Data.size() ) == Data )
		line.remove_prefix( Data.size() );
	const auto start = line.find_first_not_of( ' ' );
	if ( start == std::string_view::npos || line[start] != '{' )
		return;
	line.remove_prefix( start );
	mApi->read( nlohmann::json::parse( line.begin(), line.end(), nullptr, false, true ),
				[this]( const std::string& text, bool fromReasoning ) {
					if ( streamedResponseCb )
						streamedResponseCb( text, fromReasoning );
					( fromReasoning ? mReasoningResponse : mResponse ) += text;
				} );
}

void LLMChatCompletionRequest::onDone( Http::Response& response ) {
	if ( !mCancel && response.getStatus() == Http::Response::Ok ) {
		readStream();
		readLine( mBuffer );
		mApi->finish();
	}
	if ( doneCb )
		doneCb( *this, response );
}

LLMChatCompletionRequest::~LLMChatCompletionRequest() {
	cancelCb = nullptr;
	doneCb = nullptr;
	streamedResponseCb = nullptr;
	cancel( true );
}

// Model generation can outlast a fixed HTTP transfer deadline even as tokens keep arriving.
void LLMChatCompletionRequest::request() {
	mCancel = false;
	mCancelled = false;
	mHadProgress = false;
	mBuffer.clear();
	Http::Response res = mHttp->downloadRequest( mRequest, mStream, Time::Zero );
	onDone( res );
}

void LLMChatCompletionRequest::requestAsync() {
	mCancel = false;
	mCancelled = false;
	mHadProgress = false;
	mBuffer.clear();
	mRequestId = mHttp->downloadAsyncRequest(
		[this]( const Http&, Http::Request&, Http::Response& res ) { onDone( res ); }, mRequest,
		mStream, Time::Zero );
}

void LLMChatCompletionRequest::cancel( bool resetCancelCallback ) {
	mCancel = true;
	if ( mRequestId )
		mHttp->setCancelRequest( mRequestId, resetCancelCallback );
	if ( !mHadProgress )
		onCancel();
}

const std::string& LLMChatCompletionRequest::getStream() const {
	return mStream.getStream();
}

bool LLMChatCompletionRequest::isCancelled() const {
	return mCancelled;
}

void LLMChatCompletionRequest::onCancel() {
	if ( !mCancelled && cancelCb )
		cancelCb( *this );
	mCancelled = true;
}

} // namespace ecode
