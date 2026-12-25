#include "stdafx.h"
#include "Scrub001Observer.h"

#include <tfdemo/parser.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

#include <windows.h>

#include "WrpConsole.h"
#include "WrpVEngineClient.h"

extern WrpVEngineClient * g_VEngineClient;

namespace
{
	constexpr std::uint64_t kParserTraceLimit = 64ull * 1024ull * 1024ull;
	constexpr std::uint64_t kEngineTraceLimit = 16ull * 1024ull * 1024ull;
	constexpr int kPlaybackLeadTicks = 1;

	std::string JsonQuote(std::string_view value)
	{
		std::string result;
		result.reserve(value.size() + 2);
		result.push_back('"');

		for (unsigned char ch : value)
		{
			switch (ch)
			{
			case '"': result += "\\\""; break;
			case '\\': result += "\\\\"; break;
			case '\b': result += "\\b"; break;
			case '\f': result += "\\f"; break;
			case '\n': result += "\\n"; break;
			case '\r': result += "\\r"; break;
			case '\t': result += "\\t"; break;
			default:
				if (ch < 0x20)
				{
					char escaped[7];
					std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(ch));
					result += escaped;
				}
				else result.push_back(static_cast<char>(ch));
				break;
			}
		}

		result.push_back('"');
		return result;
	}

	std::string JsonFloat(float value)
	{
		if (!std::isfinite(value)) return "null";
		std::ostringstream stream;
		stream << std::setprecision(9) << value;
		return stream.str();
	}

	class JsonlWriter
	{
	public:
		JsonlWriter(const std::string &path, std::uint64_t limit) : m_Limit(limit)
		{
			m_File.open(path, std::ios::binary | std::ios::out | std::ios::trunc);
		}

		bool IsOpen() const { return m_File.is_open() && m_File.good(); }
		std::uint64_t Bytes() const { return m_Bytes; }

		bool Write(const std::string &line)
		{
			if (m_Truncated || !m_File.good()) return false;

			const std::string data = line + "\n";
			if (m_Bytes + data.size() > m_Limit)
			{
				const std::string marker = "{\"type\":\"trace_limit_reached\"}\n";
				if (m_Bytes + marker.size() <= m_Limit)
				{
					m_File.write(marker.data(), static_cast<std::streamsize>(marker.size()));
					m_Bytes += marker.size();
				}
				m_Truncated = true;
				return false;
			}

			m_File.write(data.data(), static_cast<std::streamsize>(data.size()));
			if (!m_File.good())
			{
				m_Truncated = true;
				return false;
			}

			m_Bytes += data.size();
			if (++m_LinesSinceFlush >= 32) Flush();
			return true;
		}

		void Flush()
		{
			if (m_File.is_open()) m_File.flush();
			m_LinesSinceFlush = 0;
		}

		void Close()
		{
			if (m_File.is_open())
			{
				Flush();
				m_File.close();
			}
		}

	private:
		std::ofstream m_File;
		std::uint64_t m_Limit = 0;
		std::uint64_t m_Bytes = 0;
		unsigned m_LinesSinceFlush = 0;
		bool m_Truncated = false;
	};

	struct TraceStop : std::runtime_error
	{
		explicit TraceStop(const std::string &reason) : std::runtime_error(reason) {}
	};

	struct ObserverShared
	{
		std::atomic<bool> cancel{ false };
		std::atomic<bool> livePlaying{ false };
		std::atomic<int> liveTick{ -1 };
		std::atomic<int> totalTicks{ -1 };
		std::atomic<bool> livePaused{ false };
		std::atomic<bool> liveSkipping{ false };
		std::atomic<int> parserTick{ -1 };
		std::atomic<std::uint64_t> packets{ 0 };
		std::atomic<std::uint64_t> messages{ 0 };
		std::atomic<std::uint64_t> entityChanges{ 0 };
		std::atomic<std::uint64_t> parserBytes{ 0 };
		std::mutex waitMutex;
		std::condition_variable waitCondition;
	};

	const char *EntityChangeName(tfdemo::EntityChange::Kind kind)
	{
		switch (kind)
		{
		case tfdemo::EntityChange::Kind::Created: return "created";
		case tfdemo::EntityChange::Kind::Entered: return "entered";
		case tfdemo::EntityChange::Kind::Updated: return "updated";
		case tfdemo::EntityChange::Kind::Left: return "left";
		case tfdemo::EntityChange::Kind::Deleted: return "deleted";
		default: return "unknown";
		}
	}

	std::string EventValueJson(const tfdemo::GameEventValue &value)
	{
		return std::visit([](const auto &item) -> std::string
		{
			using T = std::decay_t<decltype(item)>;
			if constexpr (std::is_same_v<T, std::string>) return JsonQuote(item);
			else if constexpr (std::is_same_v<T, float>) return JsonFloat(item);
			else if constexpr (std::is_same_v<T, bool>) return item ? "true" : "false";
			else return std::to_string(item);
		}, value);
	}


	constexpr std::uint64_t kMaxDemoBytes = 512ull * 1024ull * 1024ull;

	tfdemo::DemoFile OpenDemoBounded(const std::string &path)
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		if (!file)
			throw std::runtime_error("cannot open demo file: " + path);

		const std::streamoff size = file.tellg();
		if (size < 0)
			throw std::runtime_error("cannot determine demo file size: " + path);
		if (static_cast<std::uint64_t>(size) > kMaxDemoBytes)
			throw std::runtime_error("demo exceeds the 512 MiB observer input limit");
		if (static_cast<std::uint64_t>(size) > (std::numeric_limits<std::size_t>::max)() ||
			size > (std::numeric_limits<std::streamsize>::max)())
			throw std::runtime_error("demo is too large for this platform");

		std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
		file.seekg(0);
		if (!bytes.empty() && !file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
			throw std::runtime_error("cannot read demo file: " + path);

		return tfdemo::DemoFile(tfdemo::Bytes::take(std::move(bytes)));
	}

	class ParserTraceHandler final : public tfdemo::DemoHandler
	{
	public:
		ParserTraceHandler(JsonlWriter &writer, ObserverShared &shared)
			: m_Writer(writer), m_Shared(shared) {}

		void on_header(const tfdemo::ParserState &state) override
		{
			const auto &h = state.header();
			std::ostringstream row;
			row << "{\"type\":\"demo_header\""
				<< ",\"demo_protocol\":" << h.demo_protocol
				<< ",\"network_protocol\":" << h.network_protocol
				<< ",\"server_name\":" << JsonQuote(h.server_name)
				<< ",\"client_name\":" << JsonQuote(h.client_name)
				<< ",\"map_name\":" << JsonQuote(h.map_name)
				<< ",\"game_directory\":" << JsonQuote(h.game_directory)
				<< ",\"playback_time\":" << JsonFloat(h.playback_time)
				<< ",\"playback_ticks\":" << h.playback_ticks
				<< ",\"playback_frames\":" << h.playback_frames
				<< ",\"signon_length\":" << h.signon_length << "}";
			Record(row.str());
		}

		void on_packet(const tfdemo::ParserState &state, const tfdemo::Packet &packet) override
		{
			WaitForPlayback(packet.tick);
			m_Shared.parserTick.store(packet.tick, std::memory_order_relaxed);
			m_Shared.packets.fetch_add(1, std::memory_order_relaxed);

			std::ostringstream row;
			row << "{\"type\":\"demo_packet\""
				<< ",\"demo_tick\":" << packet.tick
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"packet_type\":" << JsonQuote(tfdemo::to_string(packet.type))
				<< ",\"entities_before\":" << state.entities().size();

			if (const auto *frame = std::get_if<tfdemo::MessagePacket>(&packet.body))
				row << ",\"sequence_in\":" << frame->sequence_in << ",\"sequence_out\":" << frame->sequence_out;

			row << "}";
			Record(row.str());
		}

		void on_message(const tfdemo::ParserState &state, const tfdemo::Message &message,
			const tfdemo::MessageSpan &span) override
		{
			m_Shared.messages.fetch_add(1, std::memory_order_relaxed);
			std::ostringstream row;
			row << "{\"type\":\"net_message\""
				<< ",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"message_type\":" << JsonQuote(tfdemo::to_string(tfdemo::message_type(message)))
				<< ",\"begin_bit\":" << span.begin << ",\"end_bit\":" << span.end;

			if (const auto *pe = std::get_if<tfdemo::PacketEntitiesMessage>(&message))
			{
				row << ",\"delta_from\":";
				if (pe->delta_from) row << *pe->delta_from;
				else row << "null";
				row << ",\"baseline\":" << pe->baseline
					<< ",\"updated_entries\":" << pe->updated_entries
					<< ",\"update_baseline\":" << (pe->update_baseline ? "true" : "false");
			}
			row << "}";
			Record(row.str());
		}

		void on_tick(const tfdemo::ParserState &state) override
		{
			std::ostringstream row;
			row << "{\"type\":\"net_tick\",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick() << "}";
			Record(row.str());
		}

		void on_data_tables(const tfdemo::ParserState &state) override
		{
			const auto &registry = state.send_tables();
			std::ostringstream summary;
			summary << "{\"type\":\"send_table_summary\",\"class_count\":"
				<< registry.classes().size() << ",\"table_count\":" << registry.tables().size() << "}";
			Record(summary.str());

			for (const auto &sc : registry.classes())
			{
				std::ostringstream row;
				row << "{\"type\":\"server_class\",\"class_id\":" << sc.id
					<< ",\"class_name\":" << JsonQuote(sc.name)
					<< ",\"table_name\":" << JsonQuote(sc.table_name)
					<< ",\"property_count\":" << sc.props.size() << "}";
				Record(row.str());
			}
		}

		void on_string_table_created(const tfdemo::ParserState &state,
			const tfdemo::StringTable &table) override
		{
			std::ostringstream row;
			row << "{\"type\":\"string_table_created\""
				<< ",\"demo_tick\":" << state.demo_tick()
				<< ",\"name\":" << JsonQuote(table.name())
				<< ",\"max_entries\":" << table.spec().max_entries
				<< ",\"entry_count\":" << table.size()
				<< ",\"user_data_fixed_size\":" << (table.spec().user_data_fixed_size ? "true" : "false")
				<< ",\"user_data_size\":" << table.spec().user_data_size
				<< ",\"user_data_size_bits\":" << table.spec().user_data_size_bits << "}";
			Record(row.str());

			for (int i = 0; i < table.size(); ++i)
				WriteStringTableEntry(state.demo_tick(), table, i, "initial");
		}

		void on_string_table_changed(const tfdemo::ParserState &state,
			const tfdemo::StringTable &table, const tfdemo::StringTableChange &change) override
		{
			WriteStringTableEntry(state.demo_tick(), table, change.index, change.added ? "added" : "updated");
		}

		void on_game_event_list(const tfdemo::ParserState &state) override
		{
			std::ostringstream row;
			row << "{\"type\":\"game_event_list_loaded\",\"demo_tick\":" << state.demo_tick()
				<< ",\"event_count\":" << state.game_events().descriptors().size() << "}";
			Record(row.str());
		}

		void on_game_event(const tfdemo::ParserState &state, const tfdemo::GameEvent &event) override
		{
			std::ostringstream row;
			row << "{\"type\":\"game_event\",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"name\":" << JsonQuote(event.name()) << ",\"values\":{";

			if (event.descriptor)
			{
				for (std::size_t i = 0; i < event.descriptor->keys.size() && i < event.values.size(); ++i)
				{
					if (i) row << ",";
					row << JsonQuote(event.descriptor->keys[i].name) << ":" << EventValueJson(event.values[i]);
				}
			}
			row << "}}";
			Record(row.str());
		}

		void on_user_message(const tfdemo::ParserState &state, const tfdemo::UserMessage &message) override
		{
			std::ostringstream row;
			row << "{\"type\":\"user_message\",\"demo_tick\":" << state.demo_tick()
				<< ",\"message_id\":" << message.type << ",\"message_name\":" << JsonQuote(message.name);

			if (const auto chat = tfdemo::chat_line(message))
			{
				const char *kind = chat->kind == tfdemo::ChatLine::Kind::Chat ? "chat" :
					(chat->kind == tfdemo::ChatLine::Kind::Plain ? "plain" : "notice");
				row << ",\"chat_kind\":" << JsonQuote(kind)
					<< ",\"sender\":" << JsonQuote(chat->sender)
					<< ",\"text\":" << JsonQuote(chat->text);
			}
			row << "}";
			Record(row.str());
		}

		void on_entity(const tfdemo::ParserState &state, const tfdemo::Entity &entity,
			const tfdemo::EntityChange &change) override
		{
			m_Shared.entityChanges.fetch_add(1, std::memory_order_relaxed);
			std::ostringstream row;
			row << "{\"type\":\"entity_change\""
				<< ",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"entity_index\":" << entity.index
				<< ",\"serial\":" << entity.serial
				<< ",\"change\":" << JsonQuote(EntityChangeName(change.kind))
				<< ",\"class_name\":" << JsonQuote(entity.server_class ? entity.server_class->name : "")
				<< ",\"in_pvs\":" << (entity.in_pvs ? "true" : "false")
				<< ",\"changed_properties\":[";

			bool first = true;
			if (entity.server_class)
			{
				for (int propIndex : change.changed_props)
				{
					if (propIndex < 0 || static_cast<std::size_t>(propIndex) >= entity.props.size())
						continue;
					const auto &prop = entity.server_class->prop_at(propIndex);
					if (!first) row << ",";
					first = false;
					row << "{\"table\":" << JsonQuote(prop.table_name)
						<< ",\"name\":" << JsonQuote(prop.name)
						<< ",\"value\":" << JsonQuote(tfdemo::to_string(entity.props[static_cast<std::size_t>(propIndex)]))
						<< "}";
				}
			}
			row << "]}";
			Record(row.str());
		}

		void on_temp_entity(const tfdemo::ParserState &state, const tfdemo::TempEntity &entity) override
		{
			std::ostringstream row;
			row << "{\"type\":\"temp_entity\",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"class_name\":" << JsonQuote(entity.server_class ? entity.server_class->name : "")
				<< ",\"delay\":" << JsonFloat(entity.delay)
				<< ",\"reliable\":" << (entity.reliable ? "true" : "false")
				<< ",\"properties\":[";

			bool first = true;
			if (entity.server_class)
			{
				for (std::size_t i = 0; i < entity.props.size() && i < entity.server_class->props.size(); ++i)
				{
					if (!entity.props[i].is_set()) continue;
					if (!first) row << ",";
					first = false;
					const auto &prop = entity.server_class->props[i];
					row << "{\"table\":" << JsonQuote(prop.table_name)
						<< ",\"name\":" << JsonQuote(prop.name)
						<< ",\"value\":" << JsonQuote(tfdemo::to_string(entity.props[i])) << "}";
				}
			}
			row << "]}";
			Record(row.str());
		}

		void on_sound(const tfdemo::ParserState &state, const tfdemo::Sound &sound) override
		{
			std::ostringstream row;
			row << "{\"type\":\"sound\",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"name\":" << JsonQuote(sound.name)
				<< ",\"entity_index\":" << sound.entity_index
				<< ",\"sound_index\":" << sound.sound_index
				<< ",\"flags\":" << sound.flags
				<< ",\"channel\":" << sound.channel
				<< ",\"volume\":" << JsonFloat(sound.volume)
				<< ",\"pitch\":" << sound.pitch
				<< ",\"delay\":" << JsonFloat(sound.delay)
				<< ",\"origin\":[" << JsonFloat(sound.origin.x) << ","
				<< JsonFloat(sound.origin.y) << "," << JsonFloat(sound.origin.z) << "]}";
			Record(row.str());
		}

		void on_end(const tfdemo::ParserState &state) override
		{
			const auto &d = state.diagnostics();
			std::ostringstream row;
			row << "{\"type\":\"parser_end\",\"demo_tick\":" << state.demo_tick()
				<< ",\"server_tick\":" << state.server_tick()
				<< ",\"entity_count\":" << state.entities().size()
				<< ",\"older_frame_deltas\":" << d.older_frame_deltas
				<< ",\"unknown_snapshot_tables\":" << d.unknown_snapshot_tables
				<< ",\"undecodable_user_messages\":" << d.undecodable_user_messages
				<< ",\"dropped_sound_messages\":" << d.dropped_sound_messages << "}";
			Record(row.str());
		}

	private:
		void Record(const std::string &row)
		{
			if (!m_Writer.Write(row))
				throw TraceStop("parser_trace_limit_or_write_error");
			m_Shared.parserBytes.store(m_Writer.Bytes(), std::memory_order_relaxed);
		}

		void WaitForPlayback(int packetTick)
		{
			for (;;)
			{
				if (m_Shared.cancel.load(std::memory_order_relaxed))
					throw TraceStop("cancelled");

				if (m_Shared.liveTick.load(std::memory_order_relaxed) >= packetTick - kPlaybackLeadTicks)
					return;

				if (!m_Shared.livePlaying.load(std::memory_order_relaxed))
					throw TraceStop("playback_ended_before_parser_caught_up");

				std::unique_lock<std::mutex> lock(m_Shared.waitMutex);
				m_Shared.waitCondition.wait_for(lock, std::chrono::milliseconds(100));
			}
		}

		void WriteStringTableEntry(int demoTick, const tfdemo::StringTable &table, int index, const char *change)
		{
			if (index < 0 || index >= table.size()) return;
			const auto &entry = table.entry(index);

			std::ostringstream row;
			row << "{\"type\":\"string_table_entry\",\"demo_tick\":" << demoTick
				<< ",\"table\":" << JsonQuote(table.name())
				<< ",\"index\":" << index
				<< ",\"change\":" << JsonQuote(change)
				<< ",\"text\":" << JsonQuote(entry.text)
				<< ",\"user_data_size\":";
			if (entry.user_data) row << entry.user_data->size();
			else row << "null";

			row << ",\"user_data_hex_preview\":";
			if (entry.user_data)
			{
				static const char digits[] = "0123456789abcdef";
				std::string hex;
				const std::size_t count = (std::min)(entry.user_data->size(), static_cast<std::size_t>(48));
				hex.reserve(count * 2);
				for (std::size_t i = 0; i < count; ++i)
				{
					const unsigned byte = (*entry.user_data)[i];
					hex.push_back(digits[(byte >> 4) & 0x0f]);
					hex.push_back(digits[byte & 0x0f]);
				}
				row << JsonQuote(hex);
			}
			else row << "null";
			row << "}";
			Record(row.str());
		}

		JsonlWriter &m_Writer;
		ObserverShared &m_Shared;
	};

	class Scrub001Observer
	{
	public:
		~Scrub001Observer() { Stop(); }

		bool Start(const std::string &demoPath, const std::string &requestedOutputBase)
		{
			Stop();
			if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo())
			{
				Tier0_Warning("mirv_scrub_001: start requires a demo to be playing.\n");
				return false;
			}

			auto *demoInfo = g_VEngineClient->GetDemoInfoEx();
			if (!demoInfo)
			{
				Tier0_Warning("mirv_scrub_001: demo playback tick information is unavailable.\n");
				return false;
			}

			std::string outputBase = requestedOutputBase;
			if (outputBase.empty())
			{
				std::ostringstream name;
				name << "mirv_scrub_001_" << GetCurrentProcessId() << "_" << GetTickCount64();
				outputBase = name.str();
			}

			const std::string parserPath = outputBase + ".parser.jsonl";
			const std::string enginePath = outputBase + ".engine.jsonl";
			std::unique_ptr<JsonlWriter> engineWriter(new JsonlWriter(enginePath, kEngineTraceLimit));
			if (!engineWriter->IsOpen())
			{
				Tier0_Warning("mirv_scrub_001: could not create engine trace: %s\n", enginePath.c_str());
				return false;
			}

			m_Shared.cancel.store(false);
			m_Shared.livePlaying.store(true);
			m_Shared.livePaused.store(g_VEngineClient->IsPaused());
			m_Shared.liveSkipping.store(g_VEngineClient->IsSkippingDemo());
			m_Shared.liveTick.store(demoInfo->GetDemoPlaybackTick());
			m_Shared.totalTicks.store(demoInfo->GetDemoPlaybackTotalTicks());
			m_Shared.parserTick.store(-1);
			m_Shared.packets.store(0);
			m_Shared.messages.store(0);
			m_Shared.entityChanges.store(0);
			m_Shared.parserBytes.store(0);

			m_StartTime = GetTickCount64();
			{
				std::lock_guard<std::mutex> lock(m_EngineMutex);
				m_LastEngineWriteTime = 0;
				m_EngineRows.store(0);
				m_LastEngineTick = -2;
				m_SeekEpoch = 0;
				m_LastPaused = false;
				m_LastSkipping = false;
				m_LastPlaying = false;
				m_EngineTraceTruncated = false;
				m_EngineWriter = std::move(engineWriter);
			}

			{
				std::lock_guard<std::mutex> lock(m_StatusMutex);
				m_ParserPath = parserPath;
				m_EnginePath = enginePath;
				m_ParserResult = "running";
			}

			std::ostringstream startRow;
			startRow << "{\"type\":\"session_start\",\"demo_path\":" << JsonQuote(demoPath)
				<< ",\"game_directory\":" << JsonQuote(g_VEngineClient->GetGameDirectory() ? g_VEngineClient->GetGameDirectory() : "")
				<< ",\"engine_build\":" << g_VEngineClient->GetEngineBuildNumber()
				<< ",\"engine_product_version\":" << JsonQuote(g_VEngineClient->GetProductVersionString() ? g_VEngineClient->GetProductVersionString() : "")
				<< ",\"initial_playback_tick\":" << m_Shared.liveTick.load()
				<< ",\"total_ticks\":" << m_Shared.totalTicks.load()
				<< ",\"parser_trace_limit_bytes\":" << kParserTraceLimit
				<< ",\"engine_trace_limit_bytes\":" << kEngineTraceLimit
				<< ",\"max_demo_input_bytes\":" << kMaxDemoBytes
				<< ",\"parser_mode\":\"independent_demo_file_parser_paced_to_engine_tick\"}";
			{
				std::lock_guard<std::mutex> lock(m_EngineMutex);
				if (!m_EngineWriter)
				{
					Tier0_Warning("mirv_scrub_001: engine trace writer was not available.\n");
					return false;
				}
				m_EngineWriter->Write(startRow.str());
				m_Active.store(true);
				m_ParserDone.store(false);
			}

			try
			{
				m_Worker = std::thread([this, demoPath, parserPath]() { RunParser(demoPath, parserPath); });
			}
			catch (const std::exception &error)
			{
				m_Active.store(false);
				m_ParserDone.store(true);
				{
					std::lock_guard<std::mutex> lock(m_EngineMutex);
					if (m_EngineWriter)
					{
						m_EngineWriter->Write("{\"type\":\"start_error\",\"message\":" + JsonQuote(error.what()) + "}");
						m_EngineWriter->Close();
						m_EngineWriter.reset();
					}
				}
				Tier0_Warning("mirv_scrub_001: could not start parser worker: %s\n", error.what());
				return false;
			}

			Tier0_Msg("mirv_scrub_001: read-only observer started.\n  Parser: %s\n  Engine: %s\n",
				parserPath.c_str(), enginePath.c_str());
			return true;
		}

		void OnEngineFrame(bool playing, int tick, int totalTicks, bool paused, bool skipping)
		{
			if (!m_Active.load(std::memory_order_relaxed))
				return;

			m_Shared.livePlaying.store(playing, std::memory_order_relaxed);
			m_Shared.liveTick.store(tick, std::memory_order_relaxed);
			m_Shared.totalTicks.store(totalTicks, std::memory_order_relaxed);
			m_Shared.livePaused.store(paused, std::memory_order_relaxed);
			m_Shared.liveSkipping.store(skipping, std::memory_order_relaxed);
			m_Shared.waitCondition.notify_all();

			std::lock_guard<std::mutex> lock(m_EngineMutex);
			if (!m_EngineWriter || m_EngineTraceTruncated)
				return;

			const std::uint64_t elapsed = GetTickCount64() - m_StartTime;
			const bool tickChanged = tick != m_LastEngineTick;
			const bool stateChanged = paused != m_LastPaused || skipping != m_LastSkipping || playing != m_LastPlaying;
			if (!tickChanged && !stateChanged && elapsed - m_LastEngineWriteTime < 250)
				return;

			if (tick >= 0 && m_LastEngineTick >= 0 && tick < m_LastEngineTick)
				++m_SeekEpoch;

			std::ostringstream row;
			row << "{\"type\":\"engine_sample\",\"elapsed_ms\":" << elapsed
				<< ",\"playing\":" << (playing ? "true" : "false")
				<< ",\"playback_tick\":" << tick
				<< ",\"total_ticks\":" << totalTicks
				<< ",\"paused\":" << (paused ? "true" : "false")
				<< ",\"skipping\":" << (skipping ? "true" : "false")
				<< ",\"seek_epoch\":" << m_SeekEpoch
				<< ",\"parser_tick\":" << m_Shared.parserTick.load(std::memory_order_relaxed)
				<< ",\"parser_packets\":" << m_Shared.packets.load(std::memory_order_relaxed) << "}";

			if (!m_EngineWriter->Write(row.str()))
				m_EngineTraceTruncated = true;
			else
				m_EngineRows.fetch_add(1, std::memory_order_relaxed);

			m_LastEngineTick = tick;
			m_LastPaused = paused;
			m_LastSkipping = skipping;
			m_LastPlaying = playing;
			m_LastEngineWriteTime = elapsed;
		}

		void Status()
		{
			std::string parserPath, enginePath, result;
			{
				std::lock_guard<std::mutex> lock(m_StatusMutex);
				parserPath = m_ParserPath;
				enginePath = m_EnginePath;
				result = m_ParserResult;
			}

			Tier0_Msg(
				"mirv_scrub_001 status:\n"
				"  observer: %s\n"
				"  parser: %s (tick %i, packets %llu, messages %llu, entity changes %llu, %llu bytes)\n"
				"  engine: tick %i / %i, paused %s, skipping %s (%llu rows)\n"
				"  result: %s\n  parser file: %s\n  engine file: %s\n",
				m_Active.load() ? "active" : "inactive",
				m_ParserDone.load() ? "finished" : "running",
				m_Shared.parserTick.load(),
				static_cast<unsigned long long>(m_Shared.packets.load()),
				static_cast<unsigned long long>(m_Shared.messages.load()),
				static_cast<unsigned long long>(m_Shared.entityChanges.load()),
				static_cast<unsigned long long>(m_Shared.parserBytes.load()),
				m_Shared.liveTick.load(),
				m_Shared.totalTicks.load(),
				m_Shared.livePaused.load() ? "yes" : "no",
				m_Shared.liveSkipping.load() ? "yes" : "no",
				static_cast<unsigned long long>(m_EngineRows.load()),
				result.c_str(), parserPath.c_str(), enginePath.c_str());
		}

		void Stop()
		{
			const bool hadSession = m_Active.exchange(false);
			m_Shared.cancel.store(true);
			m_Shared.waitCondition.notify_all();

			if (m_Worker.joinable())
				m_Worker.join();

			{
				std::lock_guard<std::mutex> lock(m_EngineMutex);
				if (m_EngineWriter)
				{
					std::ostringstream row;
					row << "{\"type\":\"session_stop\",\"parser_packets\":" << m_Shared.packets.load()
						<< ",\"parser_messages\":" << m_Shared.messages.load()
						<< ",\"entity_changes\":" << m_Shared.entityChanges.load()
						<< ",\"engine_rows\":" << m_EngineRows.load()
						<< ",\"engine_trace_truncated\":" << (m_EngineTraceTruncated ? "true" : "false") << "}";
					m_EngineWriter->Write(row.str());
					m_EngineWriter->Close();
					m_EngineWriter.reset();
				}
			}

			if (hadSession)
			{
				std::string result;
				{
					std::lock_guard<std::mutex> lock(m_StatusMutex);
					result = m_ParserResult;
				}
				Tier0_Msg("mirv_scrub_001: stopped. Parser result: %s\n", result.c_str());
			}
		}

	private:
		void RunParser(const std::string &demoPath, const std::string &parserPath)
		{
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
			JsonlWriter writer(parserPath, kParserTraceLimit);
			if (!writer.IsOpen())
			{
				SetParserResult("could_not_create_parser_trace");
				m_ParserDone.store(true);
				return;
			}

			try
			{
				tfdemo::DemoFile demo = OpenDemoBounded(demoPath);
				tfdemo::ParseOptions options;
				options.entities = true;
				options.temp_entities = true;
				options.sounds = true;

				tfdemo::DemoParser parser(std::move(demo), options);
				ParserTraceHandler handler(writer, m_Shared);
				while (parser.step(handler))
				{
					m_Shared.parserTick.store(parser.state().demo_tick(), std::memory_order_relaxed);
					m_Shared.parserBytes.store(writer.Bytes(), std::memory_order_relaxed);
					if (m_Shared.cancel.load(std::memory_order_relaxed))
						throw TraceStop("cancelled");
				}

				std::ostringstream row;
				row << "{\"type\":\"parser_summary\",\"finished\":true"
					<< ",\"ended_with_stop\":" << (parser.ended_with_stop() ? "true" : "false")
					<< ",\"final_demo_tick\":" << parser.state().demo_tick()
					<< ",\"final_server_tick\":" << parser.state().server_tick()
					<< ",\"final_entity_count\":" << parser.state().entities().size()
					<< ",\"packets\":" << m_Shared.packets.load()
					<< ",\"messages\":" << m_Shared.messages.load()
					<< ",\"entity_changes\":" << m_Shared.entityChanges.load() << "}";
				writer.Write(row.str());
				SetParserResult(parser.ended_with_stop() ? "finished_with_stop_frame" : "finished_without_stop_frame");
			}
			catch (const TraceStop &stop)
			{
				writer.Write("{\"type\":\"parser_stopped\",\"reason\":" + JsonQuote(stop.what()) + "}");
				SetParserResult(stop.what());
			}
			catch (const std::exception &error)
			{
				writer.Write("{\"type\":\"parser_error\",\"message\":" + JsonQuote(error.what()) + "}");
				SetParserResult(std::string("parser_error: ") + error.what());
			}
			catch (...)
			{
				writer.Write("{\"type\":\"parser_error\",\"message\":\"unknown exception\"}");
				SetParserResult("parser_error_unknown_exception");
			}

			m_Shared.parserBytes.store(writer.Bytes(), std::memory_order_relaxed);
			writer.Close();
			m_ParserDone.store(true);
		}

		void SetParserResult(const std::string &result)
		{
			std::lock_guard<std::mutex> lock(m_StatusMutex);
			m_ParserResult = result;
		}

		ObserverShared m_Shared;
		std::atomic<bool> m_Active{ false };
		std::atomic<bool> m_ParserDone{ true };
		std::atomic<std::uint64_t> m_EngineRows{ 0 };
		std::thread m_Worker;
		std::unique_ptr<JsonlWriter> m_EngineWriter;
		std::mutex m_EngineMutex;
		std::mutex m_StatusMutex;
		std::string m_ParserPath;
		std::string m_EnginePath;
		std::string m_ParserResult = "idle";
		std::uint64_t m_StartTime = 0;
		std::uint64_t m_LastEngineWriteTime = 0;
		int m_LastEngineTick = -2;
		int m_SeekEpoch = 0;
		bool m_LastPaused = false;
		bool m_LastSkipping = false;
		bool m_LastPlaying = false;
		bool m_EngineTraceTruncated = false;
	};

	Scrub001Observer g_Scrub001Observer;
}

void Scrub001Observer_OnEngineFrame(bool playing, int demoTick, int totalTicks, bool paused, bool skipping)
{
	g_Scrub001Observer.OnEngineFrame(playing, demoTick, totalTicks, paused, skipping);
}

CON_COMMAND(mirv_scrub_001, "Read-only SCRUB-001 parser/engine observer (start/status/stop)")
{
	if (!args || args->ArgC() < 2)
	{
		Tier0_Msg(
			"mirv_scrub_001 start <demo.dem> [output-prefix]\n"
			"mirv_scrub_001 status\n"
			"mirv_scrub_001 stop\n"
			"The demo must already be playing; the supplied path must identify that same demo.\n"
			"The parser is paced to the engine tick; it is not a live packet hook.\n");
		return;
	}

	const char *action = args->ArgV(1);
	if (!_stricmp(action, "start"))
	{
		if (args->ArgC() < 3)
		{
			Tier0_Warning("mirv_scrub_001: expected start <demo.dem> [output-prefix]\n");
			return;
		}
		g_Scrub001Observer.Start(args->ArgV(2), args->ArgC() >= 4 ? args->ArgV(3) : "");
	}
	else if (!_stricmp(action, "status"))
	{
		g_Scrub001Observer.Status();
	}
	else if (!_stricmp(action, "stop"))
	{
		g_Scrub001Observer.Stop();
	}
	else
	{
		Tier0_Warning("mirv_scrub_001: unknown action '%s'. Use start, status or stop.\n", action);
	}
}
