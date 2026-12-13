/*
 * This file is part of the AzerothCore Project. See AUTHORS file for Copyright information
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include "RASession.h"
#include "AccountMgr.h"
#include "Config.h"
#include "DatabaseEnv.h"
#include "Duration.h"
#include "Log.h"
#include "MotdMgr.h"
#include "QueryResult.h"
#include "SRP6.h"
#include "Util.h"
#include "World.h"
#include <boost/asio/buffer.hpp>
#include <boost/asio/read_until.hpp>
#include <future>
#include <thread>

using boost::asio::ip::tcp;

Acore::Net::IpAllowList RASession::_allowList;

namespace
{
constexpr auto SocketRetryDelay = 10ms;
}

struct RASession::Command
{
    std::promise<void> finished;
    std::string output;
};

void RASession::Start()
{
    if (!_allowList.IsAllowed(_socket.remote_endpoint().address()))
    {
        LOG_INFO("commands.ra", "Refused RA connection from IP {}: not in Ra.AllowedIPs", GetRemoteIpAddress());
        return;
    }

    _socket.non_blocking(true);

    // Wait for a possible telnet negotiation without delaying shutdown.
    for (int counter = 0; counter < 10 && !World::IsStopped() && _socket.available() == 0; ++counter)
        std::this_thread::sleep_for(100ms);

    if (World::IsStopped())
        return;

    if (_socket.available() > 0)
    {
        char buf[1024] = { };
        boost::system::error_code error;
        _socket.read_some(boost::asio::buffer(buf), error);
        if (error)
            return;

        if (!Send("\xFF\xF0"))
            return;
    }

    if (!Send("Authentication Required\r\nUsername: "))
        return;

    std::string username = ReadString();
    if (username.empty())
        return;

    LOG_INFO("commands.ra", "Accepting RA connection from user {} (IP: {})", username, GetRemoteIpAddress());

    if (!Send("Password: "))
        return;

    std::string password = ReadString();
    if (password.empty())
        return;

    if (!CheckAccessLevel(username) || !CheckPassword(username, password))
    {
        Send("Authentication failed\r\n");
        return;
    }

    LOG_INFO("commands.ra", "User {} (IP: {}) authenticated correctly to RA", username, GetRemoteIpAddress());

    if (!Send(std::string(sMotdMgr->GetMotd(DEFAULT_LOCALE)) + "\r\n"))
        return;

    while (!World::IsStopped())
    {
        if (!Send("AC>"))
            return;

        std::string command = ReadString();
        if (ProcessCommand(command))
            return;
    }
}

bool RASession::Send(std::string_view data)
{
    while (!data.empty() && !World::IsStopped())
    {
        boost::system::error_code error;
        std::size_t written = _socket.write_some(boost::asio::buffer(data.data(), data.size()), error);
        if (error == boost::asio::error::would_block || error == boost::asio::error::try_again)
        {
            std::this_thread::sleep_for(SocketRetryDelay);
            continue;
        }

        if (error || written == 0)
            return false;

        data.remove_prefix(written);
    }

    return data.empty();
}

std::string RASession::ReadString()
{
    while (!World::IsStopped())
    {
        boost::system::error_code error;
        std::size_t read = boost::asio::read_until(_socket, _readBuffer, "\r\n", error);
        if (error == boost::asio::error::would_block || error == boost::asio::error::try_again)
        {
            std::this_thread::sleep_for(SocketRetryDelay);
            continue;
        }

        if (error || read == 0)
            return "";

        std::string line;
        std::istream is(&_readBuffer);
        std::getline(is, line);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        return line;
    }

    return "";
}

bool RASession::CheckAccessLevel(std::string const& user)
{
    std::string safeUser = user;

    Utf8ToUpperOnlyLatin(safeUser);

    auto* stmt = LoginDatabase.GetPreparedStatement(LOGIN_SEL_ACCOUNT_ACCESS);
    stmt->SetData(0, safeUser);

    PreparedQueryResult result = LoginDatabase.Query(stmt);
    if (!result)
    {
        LOG_INFO("commands.ra", "User {} does not exist in database", user);
        return false;
    }

    Field* fields = result->Fetch();

    if (fields[1].Get<uint8>() < sConfigMgr->GetOption<int32>("Ra.MinLevel", 3))
    {
        LOG_INFO("commands.ra", "User {} has no privilege to login", user);
        return false;
    }
    else if (fields[2].Get<int32>() != -1)
    {
        LOG_INFO("commands.ra", "User {} has to be assigned on all realms (with RealmID = '-1')", user);
        return false;
    }

    return true;
}

bool RASession::CheckPassword(std::string const& user, std::string const& pass)
{
    std::string safe_user = user;
    std::transform(safe_user.begin(), safe_user.end(), safe_user.begin(), ::toupper);
    Utf8ToUpperOnlyLatin(safe_user);

    std::string safe_pass = pass;
    Utf8ToUpperOnlyLatin(safe_pass);
    std::transform(safe_pass.begin(), safe_pass.end(), safe_pass.begin(), ::toupper);

    auto* stmt = LoginDatabase.GetPreparedStatement(LOGIN_SEL_CHECK_PASSWORD_BY_NAME);

    stmt->SetData(0, safe_user);

    if (PreparedQueryResult result = LoginDatabase.Query(stmt))
    {
        Acore::Crypto::SRP6::Salt salt = (*result)[0].Get<Binary, Acore::Crypto::SRP6::SALT_LENGTH>();
        Acore::Crypto::SRP6::Verifier verifier = (*result)[1].Get<Binary, Acore::Crypto::SRP6::VERIFIER_LENGTH>();

        if (Acore::Crypto::SRP6::CheckLogin(safe_user, safe_pass, salt, verifier))
            return true;
    }

    LOG_INFO("commands.ra", "Wrong password for user: {}", user);
    return false;
}

bool RASession::ProcessCommand(std::string& command)
{
    if (command.length() == 0)
        return true;

    LOG_INFO("commands.ra", "Received command: {}", command);

    // handle quit, exit and logout commands to terminate connection
    if (command == "quit" || command == "exit" || command == "logout")
    {
        Send("Bye\r\n");
        return true;
    }

    if (World::IsStopped())
        return true;

    auto pending = std::make_shared<Command>();
    std::future<void> finished = pending->finished.get_future();
    auto* holder = new CliCommandHolder(pending.get(), command.c_str(), &RASession::CommandPrint,
        &RASession::CommandFinished);
    // The queued command owns its callback state even if shutdown ends this session first.
    holder->m_callbackOwner = pending;
    sWorld->QueueCliCommand(holder);

    while (finished.wait_for(100ms) != std::future_status::ready)
        if (World::IsStopped())
            return true;

    return !Send(pending->output);
}

void RASession::CommandPrint(void* callbackArg, std::string_view text)
{
    static_cast<Command*>(callbackArg)->output.append(text);
}

void RASession::CommandFinished(void* callbackArg, bool /*success*/)
{
    static_cast<Command*>(callbackArg)->finished.set_value();
}
