#ifndef ECODE_LSPDOCUMENTCLIENT_HPP
#define ECODE_LSPDOCUMENTCLIENT_HPP

#include "lspprotocol.hpp"
#include <eepp/system/clock.hpp>
#include <eepp/ui/doc/syntaxhighlighter.hpp>
#include <eepp/ui/doc/textdocument.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Doc;

namespace EE { namespace UI {
class UISceneNode;
}} // namespace EE::UI

namespace ecode {

class LSPClientServer;

class LSPDocumentClient : public TextDocument::Client, public FoldRangeProvider {
  public:
	LSPDocumentClient( LSPClientServer* server, TextDocument* doc );

	~LSPDocumentClient();

	void detach();

	virtual void onDocumentLoaded( TextDocument* );
	virtual void onDocumentTextChanged( const DocumentContentChange& change );
	virtual void onDocumentUndoRedo( const TextDocument::UndoRedo& eventType );
	virtual void onDocumentCursorChange( const TextPosition& );
	virtual void onDocumentSelectionChange( const TextRange& );
	virtual void onDocumentLineCountChange( const size_t& lastCount, const size_t& newCount );
	virtual void onDocumentLineChanged( const Int64& lineIndex );
	virtual void onDocumentSaved( TextDocument* );
	virtual void onDocumentClosed( TextDocument* );
	virtual void onDocumentDirtyOnFileSystem( TextDocument* );
	virtual void onDocumentMoved( TextDocument* );
	virtual void onDocumentReloaded( TextDocument* );
	virtual void onDocumentReset( TextDocument* );
	virtual void onDocumentSyntaxDefinitionChange( const SyntaxDefinition& );
	Client::Type getTextDocumentClientType() { return TextDocument::Client::Auxiliary; }

	TextDocument* getDoc() const;

	LSPClientServer* getServer() const;

	void onServerInitialized();

	void requestSymbols();

	void requestSymbolsDelayed();

	void requestSemanticHighlighting( bool reqFull = false );

	void requestSemanticHighlightingDelayed( bool reqFull = false );

	void requestFoldRange();

	bool foldingRangeProvider() const;

	bool isRunningSemanticTokens() const;

	bool isWaitingSemanticTokensResponse() const;

	void requestCodeLens();

	bool tryRequestFoldRanges( bool requestFolds );

  protected:
	LSPClientServer* mServer{ nullptr };
	TextDocument* mDoc{ nullptr };
	String::HashType mTag{ 0 };
	String::HashType mTagSemanticTokens{ 0 };
	struct DocumentRevision {
		std::atomic<int> current{ 0 };
		// Only the ordered document queue accesses this. Zero means closed on the server.
		int sent{ 0 };
	};
	std::shared_ptr<DocumentRevision> mRevision{ std::make_shared<DocumentRevision>() };
	std::string mSemanticeResultId;
	LSPSemanticTokensDelta mSemanticTokens;
	std::vector<LSPCodeLens> mCodeLens;
	bool mRunningSemanticTokens{ false };
	bool mWaitingSemanticTokensResponse{ false };
	bool mProcessingSemanticTokensResponse{ false };
	bool mShutdown{ false };
	bool mDetached{ false };
	bool mFirstHighlight{ true };
	bool mServerInitialized{ false };

	void refreshTag();

	void queueOpen( bool reopen );

	void setupFoldRangeService();

	UISceneNode* getUISceneNode();

	void processTokens( LSPSemanticTokensDelta&& tokens, const Uint64& docModificationId );

	void highlight();
};

} // namespace ecode

#endif // ECODE_LSPDOCUMENTCLIENT_HPP
