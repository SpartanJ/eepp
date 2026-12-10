#ifndef IPROCESSFACTORY_HPP
#define IPROCESSFACTORY_HPP
// The MIT License (MIT)

// Copyright (c) 2020 Fredrik A. Kristiansen

//  Permission is hereby granted, free of charge, to any person obtaining a
//  copy of this software and associated documentation files (the "Software"),
//  to deal in the Software without restriction, including without limitation
//  the rights to use, copy, modify, merge, publish, distribute, sublicense,
//  and/or sell copies of the Software, and to permit persons to whom the
//  Software is furnished to do so, subject to the following conditions:
//
//  The above copyright notice and this permission notice shall be included in
//  all copies or substantial portions of the Software.
//
//  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
//  OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
//  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
//  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
//  FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
//  DEALINGS IN THE SOFTWARE.
#include <eterm/config.hpp>
#include <eterm/system/iprocess.hpp>
#include <eterm/terminal/ipseudoterminal.hpp>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

using namespace eterm::System;
using namespace eterm::Terminal;

namespace eterm { namespace System {

class EE_ETERM_API IProcessFactory {
  public:
	IProcessFactory() = default;

	virtual ~IProcessFactory() = default;

	IProcessFactory( const IProcessFactory& ) = delete;

	IProcessFactory( IProcessFactory&& ) = delete;

	IProcessFactory& operator=( const IProcessFactory& ) = delete;

	IProcessFactory& operator=( IProcessFactory&& ) = delete;

	virtual std::unique_ptr<IProcess> createWithStdioPipe( const std::string& program,
														   const std::vector<std::string>& args,
														   const std::string& workingDirectory,
														   std::unique_ptr<IPipe>& outPipe,
														   bool withStderr = true ) = 0;

	virtual std::unique_ptr<IProcess>
	createWithPseudoTerminal( const std::string& program, const std::vector<std::string>& args,
							  const std::string& workingDirectory, int numColumns, int numRows,
							  std::unique_ptr<IPseudoTerminal>& outPseudoTerminalconst,
							  const std::unordered_map<std::string, std::string>& env = {} ) = 0;
};

}} // namespace eterm::System

#endif
