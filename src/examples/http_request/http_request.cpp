#include <args/args.hxx>
#include <cmath>
#include <eepp/core/memorymanager.hpp>
#include <eepp/core/string.hpp>
#include <eepp/core/uri.hpp>
#include <eepp/network/http.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/time.hpp>
#include <iostream>

using namespace EE;
using namespace EE::Network;
using namespace EE::System;

// Prints the response headers
void printResponseHeaders( Http::Response& response ) {
	Http::Response::FieldTable headers = response.getHeaders();

	std::cout << "Response:" << std::endl;
	std::cout << "HTTP/" << response.getMajorHttpVersion() << "." << response.getMinorHttpVersion()
			  << " " << response.getStatus() << " "
			  << Http::Response::statusToString( response.getStatus() ) << std::endl;

	for ( auto&& head : headers ) {
		std::cout << head.first << ": " << head.second << std::endl;
	}

	std::cout << std::endl;
}

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	args::ArgumentParser parser( "HTTP request program example" );
	args::HelpFlag help( parser, "help", "Display this help menu", { 'h', "help" } );
	args::Flag resume( parser, "continue", "Resume getting a partially-downloaded file",
					   { 'c', "continue" } );
	args::Flag compressed( parser, "compressed", "Request compressed response", { "compressed" } );
	args::ValueFlagList<std::string> postData( parser, "data", "HTTP POST data", { 'd', "data" } );
	args::ValueFlagList<std::string> postDataRaw( parser, "data-raw", "HTTP POST data RAW",
												  { "data-raw" } );
	args::ValueFlagList<std::string> postUrlEncode(
		parser, "data-urlencode",
		"Post data, similar to the other -d, --data options with the exception that this performs "
		"URL-encoding.",
		{ "data-urlencode" } );
	args::ValueFlagList<std::string> multipartData(
		parser, "multipart-data", "Specify multipart MIME data", { 'F', "form" } );
	args::ValueFlagList<std::string> headers( parser, "header", "Pass custom header(s) to server",
											  { 'H', "header" } );
	args::Flag includeHead( parser, "include", "Include protocol response headers in the output",
							{ 'i', "include" } );
	args::Flag insecure( parser, "insecure", "Allow insecure server connections when using SSL",
						 { 'k', "insecure" } );
	args::Flag location( parser, "location", "Follow redirects", { 'L', "location" } );
	args::ValueFlag<unsigned int> maxRedirs(
		parser, "max-redirs", "Maximum number of redirects allowed", { "max-redirs" } );
	args::ValueFlag<std::string> output( parser, "file", "Write to file instead of stdout",
										 { 'o', "output" } );
	args::ValueFlag<std::string> proxy( parser, "proxy", "[protocol://]host[:port] Use this proxy",
										{ 'x', "proxy" } );
	args::Flag progress( parser, "progress", "Show current progress of a download",
						 { 'p', "progress" } );
	args::Flag verbose( parser, "verbose", "Make the operation more talkative",
						{ 'v', "verbose" } );
	args::ValueFlag<std::string> requestMethod( parser, "request", "Specify request command to use",
												{ 'X', "request" } );
	args::Positional<std::string> url( parser, "URL", "The URL to request" );

	try {
		parser.ParseCLI( argc, argv );
	} catch ( const args::Help& ) {
		std::cout << parser;
		return EXIT_SUCCESS;
	} catch ( const args::ParseError& e ) {
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	} catch ( args::ValidationError& e ) {
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	}

	{
		// Create a new HTTP client
		Http http;
		Http::Request request;

		if ( !url ) {
			std::cout << parser;
			return EXIT_SUCCESS;
		} else {
			request.setVerbose( verbose );

			// If the user provided the URL, creates an instance of URI to parse it.
			URI uri( url.Get() );

			// If no scheme provided assume HTTP
			if ( uri.getScheme().empty() ) {
				uri = URI( "http://" + url.Get() );
			}

			// Allow insecure connections if requested
			if ( insecure ) {
				request.setValidateCertificate( false );
				request.setValidateHostname( false );
			}

			// Set the host and port from the URI
			http.setHost( uri );

			// Set the path and query parts for the request
			request.setUri( uri.getPathEtc() );

			// Set the headers
			for ( const std::string& header : args::get( headers ) ) {
				std::string::size_type pos = header.find_first_of( ':' );
				if ( std::string::npos != pos ) {
					std::string key( header.substr( 0, pos ) );
					std::string val( String::trim( header.substr( pos + 1 ) ) );
					request.setField( key, val );
				}
			}

			// Set the post data
			if ( postData ) {
				std::string body;
				for ( auto& data : args::get( postData ) ) {
					if ( !data.empty() && data[0] == '@' ) {
						std::string path( data.substr( 1 ) );
						String::trimInPlace( path, '"' );
						if ( FileSystem::fileExists( path ) ) {
							std::string readData;
							FileSystem::fileGet( path, readData );
							body += std::move( readData );
						}
					} else {
						String::trimInPlace( data, '"' );
						body += std::move( data );
					}
					body += "&";
				}
				if ( !body.empty() )
					body.pop_back();
				request.setMethod( Http::Request::Method::Post );
				request.setBody( std::move( body ) );
			}

			// Set the post data URL encoded
			if ( postUrlEncode ) {
				std::string body;
				for ( auto& data : args::get( postUrlEncode ) ) {
					String::trimInPlace( data, '"' );
					auto keyLen = data.find_first_of( '=' );
					if ( keyLen != std::string::npos ) {
						body += data.substr( 0, keyLen );
						body += '=';
						body += URI::encode( std::string_view{ data }.substr( keyLen + 1 ) );
					} else {
						body += std::move( data );
						body += '=';
					}
					body += "&";
				}
				if ( !body.empty() )
					body.pop_back();
				request.setMethod( Http::Request::Method::Post );
				request.setBody( std::move( body ) );
			}

			// Set the post raw data
			if ( postDataRaw ) {
				std::string body;
				for ( auto& data : args::get( postDataRaw ) ) {
					String::trimInPlace( data, '"' );
					body += std::move( data );
					body += "&";
				}
				if ( !body.empty() )
					body.pop_back();
				request.setMethod( Http::Request::Method::Post );
				request.setBody( std::move( body ) );
			}

			// Set the multipart data
			if ( multipartData ) {
				Http::MultipartEntitiesBuilder builder;
				for ( const std::string& part : args::get( multipartData ) ) {
					std::string::size_type pos = part.find_first_of( "=" );
					if ( std::string::npos != pos ) {
						std::string name( part.substr( 0, pos ) );
						std::string val( part.substr( pos + 1 ) );
						if ( !val.empty() ) {
							if ( val[0] == '@' ) {
								val = val.substr( 1 );
								String::trimInPlace( val, '"' );
								if ( FileSystem::fileExists( val ) ) {
									builder.addFile( name, val );
								}
							} else {
								String::trimInPlace( val, '"' );
								builder.addParameter( name, val );
							}
						}
					}
				}
				request.setMethod( Http::Request::Method::Post );
				request.setField( "Content-Type", builder.getContentType() );
				request.setBody( builder.build() );
			}

			// Set the request method
			if ( requestMethod ) {
				request.setMethod( Http::Request::methodFromString( requestMethod.Get() ) );
			}

			// If progress requested print a progress on screen
			if ( progress ) {
				request.setProgressCallback( []( const Http&, const Http::Request&,
												 const Http::Response&,
												 const Http::Request::Status& status,
												 size_t totalBytes, size_t currentBytes ) {
					if ( status != Http::Request::ContentReceived )
						return true;
					static Clock elapsed;
					static Clock tickElapsed;
					if ( tickElapsed.getElapsedTime().asMilliseconds() < 100.f &&
						 totalBytes != currentBytes )
						return true;
					tickElapsed.restart();
					double progress =
						totalBytes > 0 ? currentBytes / static_cast<double>( totalBytes ) : 0;
					Time eta( elapsed.getElapsedTime() / progress - elapsed.getElapsedTime() );
					int percent = static_cast<int>( eefloor( progress * 100. ) );
					std::string bytesProgress( String::format(
						"%s of %s", FileSystem::sizeToString( currentBytes ).c_str(),
						FileSystem::sizeToString( totalBytes ).c_str() ) );
					double downloadSpeed = currentBytes / elapsed.getElapsedTime().asSeconds();
					std::cout << "\rDownloaded " << percent << "% (" << bytesProgress << ").";

					if ( totalBytes != currentBytes ) {
						std::cout << " ETA: " << eta.toString() << ".";
					} else {
						std::cout << " Downloaded in: " << elapsed.getElapsedTime().toString()
								  << ".";
					}

					std::cout << " Download Speed: " << FileSystem::sizeToString( downloadSpeed )
							  << "/s.";
					std::cout << "          ";
					std::cout << std::flush;
					if ( totalBytes == currentBytes )
						std::cout << std::endl;
					return true;
				} );
			}

			// Set follow redirect
			request.setFollowRedirect( location.Get() );

			// Set the maximum number of redirects
			if ( maxRedirs ) {
				request.setMaxRedirects( maxRedirs.Get() );
			}

			// Set the proxy for the request
			char* http_proxy = getenv( "http_proxy" );
			std::string httpProxy;
			if ( !proxy && NULL != http_proxy ) {
				httpProxy = std::string( http_proxy );
			} else if ( proxy ) {
				httpProxy = proxy.Get();
			}

			if ( !httpProxy.empty() && httpProxy.find( "://" ) == std::string::npos ) {
				httpProxy = "http://" + httpProxy;
			}

			http.setProxy( URI( httpProxy ) );

			// Request a compressed response
			if ( compressed ) {
				request.setCompressedResponse( true );
			}

			// Resume existing download
			if ( resume ) {
				request.setContinue( true );
			}

			if ( !output ) {
				// Send the request
				Http::Response response = http.sendRequest( request );

				// Check the status code and display the result
				Http::Response::Status status = response.getStatus();

				if ( includeHead || verbose )
					printResponseHeaders( response );

				if ( status == Http::Response::Ok ) {
					std::cout << response.getBody();
				} else {
					if ( verbose ) {
						std::cout << "Error " << status << std::endl
								  << response.getStatusDescription() << std::endl;
					}
					std::cout << response.getBody();
				}
			} else {
				std::string path( output.Get() );

				// If output path is a directory guess a file name
				if ( FileSystem::isDirectory( path ) ) {
					FileSystem::dirAddSlashAtEnd( path );

					std::string lastPathSegment = uri.getLastPathSegment();

					// If there's a path end segment
					if ( !lastPathSegment.empty() ) {

						// Save with the path end segment name
						if ( !FileSystem::fileExists( path + lastPathSegment ) || resume ) {
							path += lastPathSegment;
						} else {
							path += FileSystem::fileGetNumberedFileNameFromPath( path,
																				 lastPathSegment );
						}
					} else {
						// Create a file name if no name found
						path += FileSystem::fileGetNumberedFileNameFromPath(
							path, "eepp-network-file", "-" );
					}
				}

				// Download the request response into a file
				Http::Response response = http.downloadRequest( request, path, Seconds( 5 ) );

				if ( includeHead || verbose )
					printResponseHeaders( response );
			}
		}
	}

	if ( verbose )
		MemoryManager::showResults();

	return EXIT_SUCCESS;
}
