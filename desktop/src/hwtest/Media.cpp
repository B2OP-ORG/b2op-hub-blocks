#include "Media.h"

#include <cmath>
#include <numbers>
#include <string_view>

namespace b2op::hwtest
{

using device::Bytes;

namespace
{

// ffmpeg -f lavfi -i color=red:s=160x128:r=10:d=0.2 (and green, blue) -vcodec mjpeg -q:v 31
//        -huffman default -pix_fmt yuvj420p -an clip.avi; gzip -9; base64
constexpr std::string_view kVideo =
    "H4sIAAAAAAAC/+2aSUwTYRTH33SmqxpbNtETq1a9sKloDMpiobhEVpfExMKIrYFQChY0GIUq1caEYN25DHVDbyBuXBTFjRuuFD0Abuip"
    "uAFe6jczlLRyMZxIeL/0zfdev5n3vU76n5m8TK5ep1u/HCC1UB+xSZ+XnxwEYGQtpQaryZgMAFwDBa0GEFArAWSiC5T4DXBkewSmwuca"
    "UANUVllKiQm5rCa2cnP21kz//fg8qgmfz83SAF6Cb54j2cnxJVria4VYXI+CcBByeaaunV2wZWM4WZuZiOPi2GJAEARBEARBEARBEGRW"
    "YTVbzBl+Md9/4EDsKzAg9esxiCPnN/4L32tgyI7lbFkp+RjHZvF55c/FGI3/LwSZjfA935MhAGXlVhPfcxV6uX3eAVBn6/Q6oCT8JZVc"
    "K73vIB0UKSn6FH2BALuLNRqNLIEMZrPZZrORLe/W1tpsjc5Gu91mdzqbm5s7O9vb3e4BvkPcTblIPikl4CuBktCMVCZXKFVzKKApH1Mm"
    "1SChaFrC0FIpw5CZQ2QOGI00KDI+VRacY5BHVYQk1DW1KKLT2rpCc3s9MYlFlnqlKmxB+MJFsYuXaJcuS1qxclXy6jXpGRt0mVn67Lz8"
    "gsJt23fsLGb3lOw1mvZVVu23VtccOGg7eqzBfvyE45Tz9Jmz585fuOi6dPnK1Wut12+03+y4dfvO3XudDx91P37y9NnznhcvX71+87bP"
    "3T849OHjp89fhr9+G/n+4+ev36Nj4380pGQJw9CMnC+ZklTzv0fDSCPjZUGpOXJDRXBUQp0iJK2ppa1LGZ2Y6wktsvSqwmKSBmNH+KqF"
    "ov+v5vppFT1Z82TJ3gegUZBbJ0dTUSDRAK0Bbz/MpSkSEH8dDA27HOOJox6XQwto0zLa60atodZQa6g11NqM0lr6UJpDy0nQpmXzUWuo"
    "NdQaag21NnO0NtKjdd0/vJbDZ0F8hkStodZmvtZMbE38bhDfAVWD+E4orz1fbKYD4/eywDhLFRh3zAuMIzRi/Bc/vdhsSCsAAA==";

void appendText(Bytes& out, std::string_view text)
{
    device::append(out, device::asBytes(text));
}

void appendLittle(Bytes& out, unsigned value, int size)
{
    for (int i = 0; i < size; ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

Bytes fromBase64(std::string_view text)
{
    constexpr std::string_view digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    Bytes out;
    unsigned bits = 0;
    int count = 0;
    for (const char c : text)
    {
        const std::size_t digit = digits.find(c);
        if (digit == std::string_view::npos)
            break; // "=" at the end
        bits = bits << 6 | static_cast<unsigned>(digit);
        count += 6;
        if (count >= 8)
        {
            count -= 8;
            out.push_back(static_cast<std::uint8_t>(bits >> count));
        }
    }
    return out;
}

} // namespace

Bytes toneFile(double hertz, int milliseconds)
{
    constexpr unsigned rate = 8000;
    const unsigned samples = rate * static_cast<unsigned>(milliseconds) / 1000;
    Bytes out;
    appendText(out, "RIFF");
    appendLittle(out, 36 + samples * 2, 4);
    appendText(out, "WAVEfmt ");
    appendLittle(out, 16, 4);
    appendLittle(out, 1, 2); // PCM
    appendLittle(out, 1, 2); // mono
    appendLittle(out, rate, 4);
    appendLittle(out, rate * 2, 4);
    appendLittle(out, 2, 2);
    appendLittle(out, 16, 2);
    appendText(out, "data");
    appendLittle(out, samples * 2, 4);
    for (unsigned i = 0; i < samples; ++i)
    {
        const double wave = std::sin(2 * std::numbers::pi * hertz * i / rate);
        appendLittle(out, static_cast<unsigned>(static_cast<int>(wave * 8000)), 2);
    }
    return out;
}

Bytes notesFile()
{
    Bytes track;
    const auto event = [&](std::initializer_list<std::uint8_t> bytes) { track.insert(track.end(), bytes); };
    event({0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20}); // 120 beats per minute
    for (const std::uint8_t note : {60, 64, 67})
    {
        event({0, 0x90, note, 100});
        event({48, 0x80, note, 0}); // half a beat later
    }
    event({0, 0xFF, 0x2F, 0});
    Bytes out;
    appendText(out, "MThd");
    device::appendBig(out, 6, 4);
    device::appendBig(out, 0, 2); // one track
    device::appendBig(out, 1, 2);
    device::appendBig(out, 96, 2); // ticks per beat
    appendText(out, "MTrk");
    device::appendBig(out, track.size(), 4);
    device::append(out, track);
    return out;
}

Bytes videoFileCompressed()
{
    return fromBase64(kVideo);
}

} // namespace b2op::hwtest
