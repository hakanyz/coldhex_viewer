#include "FakeDap.h"

#include <algorithm>

namespace {

constexpr std::uint8_t Ok = 1;
constexpr std::uint8_t Wait = 2;
constexpr std::uint8_t Fault = 4;
constexpr std::uint8_t NoAnswer = 7;

constexpr std::uint8_t ReadBuffer = 0xC | 2;

std::uint32_t get32(std::span<const std::uint8_t> bytes)
{
    return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (std::uint32_t{bytes[3]} << 24);
}

void put32(std::vector<std::uint8_t> &bytes, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

} // namespace

FakeDap::FakeDap(Settings &settings, MockProbe &memory)
    : m_settings(settings)
    , m_memory(memory)
{
}

bool FakeDap::open()
{
    m_settings.closed = false;
    return m_settings.pluggedIn;
}

void FakeDap::close()
{
    m_settings.closed = true;
}

bool FakeDap::exchange(std::span<const std::uint8_t> request, Bytes &response)
{
    if (!m_settings.pluggedIn || request.size() > m_hostPacketSize
        || request.size() > m_settings.packetSize) {
        return false;
    }
    ++m_settings.packets;

    const std::uint8_t command = request[0];
    request = request.subspan(1);
    response = {command};
    switch (command) {
    case 0x00: // info
        if (request[0] == 0xFF) {
            response.insert(response.end(),
                            {2, static_cast<std::uint8_t>(m_settings.packetSize),
                             static_cast<std::uint8_t>(m_settings.packetSize >> 8)});
        } else {
            response.push_back(0);
        }
        break;
    case 0x02: // connect
        response.push_back(request[0] == 1 ? 1 : 0);
        break;
    case 0x04: // transfer configure
        m_retries = request[1] | (request[2] << 8);
        response.push_back(0);
        break;
    case 0x05:
        transfer(request, response);
        break;
    case 0x08: { // write abort
        std::uint32_t flags = get32(request.subspan(1));
        swd(0x0, flags);
        response.push_back(0);
        break;
    }
    case 0x11:
        m_settings.clock = get32(request);
        response.push_back(0);
        break;
    case 0x12:
        sequence(request);
        response.push_back(0);
        break;
    case 0x01: // LED
    case 0x03: // disconnect
    case 0x13: // SWD configure
        response.push_back(0);
        break;
    default:
        response = {0xFF};
        break;
    }
    if (response.size() > m_settings.packetSize) {
        return false; // real firmware would overwrite its buffer
    }
    if (m_settings.padResponses) {
        response.resize(m_settings.packetSize);
    }
    return true;
}

void FakeDap::resetTarget()
{
    m_selected = false;
    m_idRead = false;
    m_powered = false;
    m_error = false;
    m_csw = 0;
}

void FakeDap::sequence(std::span<const std::uint8_t> request)
{
    const std::size_t count = request[0] ? request[0] : 256;
    m_bits.insert(m_bits.end(), request.begin() + 1, request.begin() + 1 + (count + 7) / 8);

    // 50 ones, the switch to SWD, 50 ones, and an idle cycle
    const Bytes ones(7, 0xFF);
    Bytes expected = ones;
    expected.insert(expected.end(), {0x9E, 0xE7});
    expected.insert(expected.end(), ones.begin(), ones.end());
    expected.push_back(0);
    if (m_bits.size() >= expected.size()
        && std::equal(expected.rbegin(), expected.rend(), m_bits.rbegin())) {
        m_selected = true;
        m_idRead = false;
    }
}

void FakeDap::transfer(std::span<const std::uint8_t> request, Bytes &response)
{
    const std::size_t count = request[1];
    request = request.subspan(2);
    Bytes values;
    std::uint8_t ack = 0;
    std::uint8_t done = 0;
    bool readPending = false;
    bool writePending = false;
    std::uint32_t data = 0;

    const auto fetchPending = [&](std::uint8_t with) {
        ack = retrying(with, data);
        if (ack == Ok) {
            put32(values, data);
        }
        return ack == Ok;
    };

    std::size_t i = 0;
    for (; i < count; ++i) {
        const std::uint8_t access = request[0];
        request = request.subspan(1);
        const bool isAp = access & 1;
        if (access & 2) {
            if (readPending) {
                if (!fetchPending(isAp ? access : ReadBuffer)) {
                    break;
                }
                readPending = isAp;
            } else if (isAp) {
                ack = retrying(access, data);
                if (ack != Ok) {
                    break;
                }
                readPending = true;
            }
            if (!isAp) {
                ack = retrying(access, data);
                if (ack != Ok) {
                    break;
                }
                put32(values, data);
            }
            writePending = false;
        } else {
            if (readPending && !fetchPending(ReadBuffer)) {
                break;
            }
            readPending = false;
            data = get32(request);
            request = request.subspan(4);
            ack = retrying(access, data);
            if (ack != Ok) {
                break;
            }
            writePending = true;
        }
        ++done;
    }
    if (i == count && ack == Ok) {
        if (readPending) {
            fetchPending(ReadBuffer);
        } else if (writePending) {
            ack = retrying(ReadBuffer, data);
        }
    }
    response.push_back(done);
    response.push_back(ack);
    response.insert(response.end(), values.begin(), values.end());
}

std::uint8_t FakeDap::retrying(std::uint8_t request, std::uint32_t &data)
{
    std::uint8_t ack = swd(request, data);
    for (int i = 0; i < m_retries && ack == Wait; ++i) {
        ack = swd(request, data);
    }
    return ack;
}

std::uint8_t FakeDap::swd(std::uint8_t request, std::uint32_t &data)
{
    m_bits.clear();
    if (!m_settings.targetPowered) {
        resetTarget();
        return NoAnswer;
    }
    const bool isAp = request & 1;
    const bool read = request & 2;
    const std::uint8_t address = request & 0xC;
    if (!m_selected || (!m_idRead && (isAp || !read || address != 0))) {
        return NoAnswer;
    }

    if (!isAp) {
        switch (address) {
        case 0x0:
            if (read) {
                m_idRead = true;
                data = 0x2BA01477;
            } else if (data & 0x1E) {
                m_error = false;
            }
            return Ok;
        case 0x4:
            // Can be read also with an error pending.
            if (read) {
                data = (m_powered ? 0xF0000000 : 0) | (m_error ? 0x20 : 0);
                return Ok;
            }
            if (m_error) {
                return Fault;
            }
            m_powered = m_settings.debugPowerWorks && (data & 0x50000000) == 0x50000000;
            return Ok;
        default:
            if (m_error) {
                return Fault;
            }
            if (read) {
                data = m_readBuffer;
            }
            return Ok;
        }
    }

    if (m_error || !m_powered) {
        return Fault;
    }
    if (m_settings.skipAccesses > 0) {
        --m_settings.skipAccesses;
    } else if (m_settings.disturbed > 0) {
        --m_settings.disturbed;
        m_selected = false; // listens again after a reset of the line
        return NoAnswer;
    }
    if (m_settings.waitAnswers > 0) {
        --m_settings.waitAnswers;
        return Wait;
    }
    // A read answers with the result of the one before.
    const std::uint32_t previous = m_readBuffer;
    switch (address) {
    case 0x0:
        read ? m_readBuffer = m_csw : m_csw = data;
        break;
    case 0x4:
        read ? m_readBuffer = m_tar : m_tar = data;
        break;
    case 0xC:
        accessMemory(read, data);
        break;
    default:
        break;
    }
    if (read) {
        data = previous;
    }
    return Ok;
}

void FakeDap::accessMemory(bool read, std::uint32_t &data)
{
    const std::uint32_t size = 1u << (m_csw & 7);
    ProbeStatus status = ProbeStatus::BusFault;
    if (read) {
        std::uint32_t word = 0;
        m_settings.reads.emplace_back(m_tar, size);
        status = m_memory.readMem32(m_tar & ~3u, {&word, 1});
        m_readBuffer = word;
    } else {
        ++m_settings.writes;
        const std::uint32_t value = data >> (8 * (m_tar % 4));
        status = size == 4   ? m_memory.writeMem32(m_tar, data)
            : size == 2 ? m_memory.writeMem16(m_tar, static_cast<std::uint16_t>(value))
                        : m_memory.writeMem8(m_tar, static_cast<std::uint8_t>(value));
    }
    m_error = status != ProbeStatus::Ok;
    if ((m_csw & 0x30) == 0x10) {
        // Only ten bits count up.
        m_tar = (m_tar & ~0x3FFu) | ((m_tar + size) & 0x3FF);
    }
}
