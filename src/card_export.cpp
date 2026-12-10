#include "card_export.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "card_recordings.h"
#include "contacts.h"
#include "mesh_radio.h"
#include "mesh_text.h"
#include "phone_history.h"
#include "sms_inbox.h"

namespace CardExport {
namespace {
constexpr unsigned LastId = 99999;
struct Format {
    const char* label;
    const char* description;
    const char* prefix;
    const char* extension;
};
constexpr Format Formats[] = {
    {"Contacts", "Local address book (.vcf)", "contacts", "vcf"},
    {"Call history", "Recent calls (.json)", "calls", "json"},
    {"SMS inbox", "Received SMS on modem/SIM (.json)", "sms", "json"},
    {"LoRa inbox", "Received LoRa texts (.json)", "lora", "json"},
};
static_assert(sizeof(Formats) / sizeof(*Formats) == static_cast<unsigned>(Dataset::Count), "One format per dataset");

const char* jsonBool(bool value) { return value ? "true" : "false"; }

void jsonChunk(FILE* file, const char* text)
{
    while (*text && !ferror(file)) {
        const char* const start = text;
        const uint32_t code = MeshText::next(text);
        if (code == '?' && static_cast<unsigned char>(*start) >= 0x80) {
            fputs("\\ufffd", file);
        } else if (code < 0x20) {
            fprintf(file, "\\u%04x", static_cast<unsigned>(code));
        } else {
            if (code == '"' || code == '\\') fputc('\\', file);
            fwrite(start, 1, text - start, file);
        }
    }
}

void jsonString(FILE* file, const char* text)
{
    fputc('"', file);
    jsonChunk(file, text);
    fputc('"', file);
}

void jsonTimestamp(FILE* file, uint32_t seconds, unsigned long long epoch = 0)
{
    if (seconds) fprintf(file, "%llu", epoch + seconds);
    else fputs("null", file);
}

void vCardLine(FILE* file, const char* prefix, const char* value)
{
    fputs(prefix, file);
    size_t width = strlen(prefix);
    while (*value && !ferror(file)) {
        const char* const start = value;
        const uint32_t code = MeshText::next(value);
        const bool escape = code == '\\' || code == ';' || code == ',' || code == '\n' || code == '\r';
        const size_t bytes = value - start + escape;
        if (width + bytes > 75) {
            fputs("\r\n ", file);
            width = 1;
        }
        if (escape) fputc('\\', file);
        if (code == '\n' || code == '\r') fputc('n', file);
        else fwrite(start, 1, value - start, file);
        width += bytes;
    }
    fputs("\r\n", file);
}

void contacts(FILE* file, unsigned count)
{
    for (unsigned i = 0; i < count && !ferror(file); ++i) {
        const auto& contact = Contacts::at(i);
        fputs("BEGIN:VCARD\r\nVERSION:4.0\r\n", file);
        vCardLine(file, "FN:", contact.name);
        vCardLine(file, "TEL;VALUE=text:", contact.phone);
        fputs("END:VCARD\r\n", file);
    }
}

void calls(FILE* file, const PhoneHistory& history, unsigned count)
{
    for (unsigned i = 0; i < count && !ferror(file); ++i) {
        const auto& call = history.at(i);
        fputs(i ? ",\n    {\"number\":" : "\n    {\"number\":", file);
        jsonString(file, call.number);
        fputs(",\"type\":", file);
        jsonString(file, PhoneHistory::label(call.kind));
        fputs(",\"started_unix\":", file);
        jsonTimestamp(file, call.utc);
        fprintf(file, ",\"duration_seconds\":%lu}", static_cast<unsigned long>(call.seconds));
    }
}

void sms(FILE* file, const Sms::Inbox& inbox, unsigned count)
{
    constexpr unsigned long long SmsEpoch = 946684800ULL; // 2000-01-01 UTC
    for (unsigned i = 0; i < count && !ferror(file); ++i) {
        const auto& entry = inbox.at(i);
        const auto& latest = inbox.part(entry.latest).message;
        bool modem = false;
        bool sim = false;
        for (const auto record : entry.records) {
            const auto store = inbox.part(record).store;
            modem |= store == Sms::Store::Modem;
            sim |= store == Sms::Store::Sim;
        }
        fputs(i ? ",\n    {\"sender\":" : "\n    {\"sender\":", file);
        jsonString(file, latest.sender);
        fputs(",\"received_unix\":", file);
        jsonTimestamp(file, latest.receivedAt, SmsEpoch);
        fprintf(file, ",\"received_parts\":%u,\"total_parts\":%u,\"unread\":%s,\"stored_on\":%s",
                entry.receivedParts, latest.totalParts > 1 ? static_cast<unsigned>(latest.totalParts) : 1U,
                jsonBool(entry.unread), modem && sim ? "[\"modem\",\"sim\"]" : modem ? "[\"modem\"]" : "[\"sim\"]");
        fputs(",\"text\":\"", file);
        inbox.visitText(entry, [file](const char* chunk) { jsonChunk(file, chunk); });
        fputs("\"}", file);
    }
}

void lora(FILE* file, unsigned count)
{
    const unsigned available = MeshRadio::messageCount();
    for (unsigned i = 0, written = 0; i < available && written < count && !ferror(file); ++i) {
        const auto& message = *MeshRadio::message(i);
        if (message.channelToken) continue;
        char sender[MeshPacket::MaxName + 1]{};
        MeshRadio::senderName(message.from, sender, sizeof(sender));
        fprintf(file, "%s\n    {\"sender_id\":\"!%08lx\",\"sender\":", written++ ? "," : "",
                static_cast<unsigned long>(message.from));
        jsonString(file, sender);
        fputs(",\"preset\":", file);
        jsonString(file, MeshRadio::channelName(message.preset));
        fprintf(file, ",\"rssi_dbm\":%d,\"direct\":%s,\"encrypted\":%s,\"reaction\":%s,\"unread\":%s,\"text\":",
                message.signal.rssi, jsonBool(message.direct), jsonBool(message.encrypted), jsonBool(message.reaction),
                jsonBool(message.unread));
        jsonString(file, message.text);
        fputc('}', file);
    }
}

void writeExport(FILE* file, Dataset dataset, const Result& result, const PhoneHistory& history, const Sms::Inbox* inbox)
{
    if (dataset == Dataset::Contacts) {
        contacts(file, result.records);
        return;
    }
    const auto& format = Formats[static_cast<unsigned>(dataset)];
    fprintf(file, "{\n  \"version\":1,\n  \"dataset\":\"%s\",\n  \"limited\":%s,\n  \"records\":[",
            format.prefix, jsonBool(result.limited));
    switch (dataset) {
    case Dataset::Calls: calls(file, history, result.records); break;
    case Dataset::Sms: sms(file, *inbox, result.records); break;
    case Dataset::LoRa: lora(file, result.records); break;
    default: break;
    }
    fputs("\n  ]\n}\n", file);
}
}

const char* label(Dataset dataset) { return Formats[static_cast<unsigned>(dataset)].label; }
const char* description(Dataset dataset) { return Formats[static_cast<unsigned>(dataset)].description; }

const char* statusLabel(Status status)
{
    switch (status) {
    case Status::Ok: return "Saved";
    case Status::NoCard: return "Card unavailable";
    case Status::NoRecords: return "No records";
    case Status::SourceUnavailable: return "Source unavailable";
    case Status::IoError: return "Card write failed";
    case Status::NamesExhausted: return "No free filenames";
    }
    return "";
}

Result save(Dataset dataset, const PhoneHistory& history, const Sms::Inbox* inbox)
{
    Result result{};
    result.status = Status::NoCard;
    if (!CardRecordings::mount()) return result;
    result.status = Status::SourceUnavailable;
    switch (dataset) {
    case Dataset::Contacts:
        if (!Contacts::ready()) return result;
        result.records = Contacts::count();
        break;
    case Dataset::Calls:
        if (!history.stored() && !history.count()) return result;
        result.records = history.count();
        break;
    case Dataset::Sms:
        if (!inbox) return result;
        result.records = inbox->size();
        result.limited = inbox->limited();
        break;
    case Dataset::LoRa:
        for (unsigned i = 0; i < MeshRadio::messageCount(); ++i) {
            if (!MeshRadio::message(i)->channelToken) ++result.records;
        }
        break;
    default: return result;
    }
    result.status = Status::NoRecords;
    if (!result.records) return result;
    result.status = Status::IoError;
    char folder[32];
    snprintf(folder, sizeof(folder), "%s/exports", CardRecordings::MountPath);
    if (mkdir(folder, 0777) != 0 && errno != EEXIST) return result;

    const auto& format = Formats[static_cast<unsigned>(dataset)];
    for (unsigned id = 1; id <= LastId; ++id) {
        char name[sizeof(result.name)];
        char path[64];
        char temp[64];
        snprintf(name, sizeof(name), "%s-%05u.%s", format.prefix, id, format.extension);
        snprintf(path, sizeof(path), "%s/%s", folder, name);
        snprintf(temp, sizeof(temp), "%s/%s-%05u.tmp", folder, format.prefix, id);
        struct stat info;
        if (stat(path, &info) == 0) continue;
        if (errno != ENOENT) return result;
        // The ESP32 FAT driver supports fopen(), while fdopen() requires fcntl().
        FILE* file = fopen(temp, "wbx");
        if (!file && errno == EEXIST) continue;
        if (!file) return result;
        writeExport(file, dataset, result, history, inbox);
        const bool synced = !ferror(file) && fflush(file) == 0 && fsync(fileno(file)) == 0;
        const bool closed = fclose(file) == 0;
        if (!synced || !closed || rename(temp, path) != 0) {
            unlink(temp);
            return result;
        }
        result.status = Status::Ok;
        snprintf(result.name, sizeof(result.name), "%s", name);
        return result;
    }
    result.status = Status::NamesExhausted;
    return result;
}
}
