#include "stdafx.h"
#include "Scrub001Observer.h"

#include <tfdemo/parser.hpp>
#include <tfdemo/prop.hpp>

#include <algorithm>
#include <bitset>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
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
	constexpr std::uint64_t kFrameTraceLimit = 8ull * 1024ull * 1024ull;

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


	// Reconstruct the normal client's CClientFrame transmit_entity metadata
	// from the exact PacketEntities reference frame and its explicit updates.
	// This models frame-presence metadata only; it does not restore live
	// entities, baselines, or engine playback state.
	struct FrameEntityUpdate
	{
		enum class Kind { Enter, Delta, Leave, Delete, DeleteTrailer };
		int index = -1;
		Kind kind = Kind::Delta;
	};

	std::vector<FrameEntityUpdate> DecodeFrameEntityUpdates(
		const tfdemo::ParserState &state,
		const tfdemo::PacketEntitiesMessage &message,
		int &deleteTrailerCount)
	{
		if (message.updated_entries < 0 || message.updated_entries > tfdemo::kMaxEdicts)
			throw std::runtime_error("frame history: invalid PacketEntities updated-entry count");

		tfdemo::BitStream data = message.data;
		std::vector<FrameEntityUpdate> updates;
		updates.reserve(static_cast<std::size_t>(message.updated_entries) + 16);
		int previousIndex = -1;

		for (int i = 0; i < message.updated_entries; ++i)
		{
			const std::int64_t nextIndex =
				static_cast<std::int64_t>(previousIndex) + 1 + data.read_ubit_var();
			if (nextIndex < 0 || nextIndex >= tfdemo::kMaxEdicts)
				throw std::runtime_error("frame history: entity index is outside TF2 MAX_EDICTS");

			const int index = static_cast<int>(nextIndex);
			previousIndex = index;

			FrameEntityUpdate update;
			update.index = index;

			const bool first = data.read_bool();
			if (!first)
			{
				if (data.read_bool())
				{
					update.kind = FrameEntityUpdate::Kind::Enter;
					const int classId = static_cast<int>(data.read_bits(state.send_tables().class_bits()));
					(void)data.read_bits(tfdemo::kEntitySerialBits);
					const auto &serverClass = state.send_tables().server_class(classId);
					tfdemo::decode_props(data, serverClass);
				}
				else
				{
					update.kind = FrameEntityUpdate::Kind::Delta;
					const tfdemo::Entity *entity = state.entity(index);
					if (!entity || !entity->server_class)
						throw std::runtime_error("frame history: delta entry has no parser-side entity class");
					tfdemo::decode_props(data, *entity->server_class);
				}
			}
			else
			{
				update.kind = data.read_bool()
					? FrameEntityUpdate::Kind::Delete
					: FrameEntityUpdate::Kind::Leave;
			}

			updates.push_back(update);
		}

		deleteTrailerCount = 0;
		if (message.delta_from)
		{
			while (data.read_bool())
			{
				const int index = static_cast<int>(data.read_bits(tfdemo::kEntityIndexBits));
				if (index < 0 || index >= tfdemo::kMaxEdicts)
					throw std::runtime_error("frame history: delete-trailer index is outside TF2 MAX_EDICTS");
				updates.push_back({ index, FrameEntityUpdate::Kind::DeleteTrailer });
				++deleteTrailerCount;
			}
		}

		return updates;
	}

	class ClientFrameHistory
	{
	private:
		using EntityBits = std::bitset<tfdemo::kMaxEdicts>;

		struct Frame
		{
			tfdemo::ServerTick serverTick = 0;
			tfdemo::DemoTick demoTick = 0;
			EntityBits transmitEntities;
			int lastEntity = -1;
		};

		static std::uint64_t HashBits(const EntityBits &bits)
		{
			// Stable FNV-1a hash of the bit vector, packed low entity index first.
			std::uint64_t hash = 14695981039346656037ull;
			for (int base = 0; base < tfdemo::kMaxEdicts; base += 8)
			{
				unsigned char packed = 0;
				for (int bit = 0; bit < 8 && base + bit < tfdemo::kMaxEdicts; ++bit)
					if (bits.test(static_cast<std::size_t>(base + bit)))
						packed |= static_cast<unsigned char>(1u << bit);
				hash ^= packed;
				hash *= 1099511628211ull;
			}
			return hash;
		}

		static int LastEntity(const EntityBits &bits)
		{
			for (int i = tfdemo::kMaxEdicts - 1; i >= 0; --i)
				if (bits.test(static_cast<std::size_t>(i)))
					return i;
			// CClientFrame initializes last_entity to zero. In normal playback
			// frames with entities, the highest set bit is written by the
			// update/preserve path; keep the engine's zero fallback otherwise.
			return 0;
		}

	public:
		void Process(const tfdemo::ParserState &state, const tfdemo::PacketEntitiesMessage &message,
			const std::function<void(const std::string &)> &writeRecord)
		{
			const tfdemo::ServerTick serverTick = state.server_tick();
			const tfdemo::DemoTick demoTick = state.demo_tick();
			const std::size_t retainedBefore = m_Frames.size();

			if (serverTick <= 0)
			{
				std::ostringstream row;
				row << "{\"type\":\"client_frame\",\"demo_tick\":" << demoTick
					<< ",\"server_tick\":" << serverTick
					<< ",\"applied\":false,\"reason\":\"nonpositive_server_tick\",\"retained_frames\":" << retainedBefore << "}";
				writeRecord(row.str());
				return;
			}
			const Frame *reference = nullptr;
			if (message.delta_from)
			{
				if (*message.delta_from == serverTick)
				{
					++m_SelfReferences;
					std::ostringstream row;
					row << "{\"type\":\"client_frame\",\"demo_tick\":" << demoTick
						<< ",\"server_tick\":" << serverTick
						<< ",\"delta_from\":" << *message.delta_from
						<< ",\"applied\":false,\"reason\":\"self_reference\",\"retained_frames\":" << retainedBefore << "}";
					writeRecord(row.str());
					return;
				}

				// CClientFrameManager::GetClientFrame searches oldest to newest
				// and returns the first exact tick match.
				for (const Frame &frame : m_Frames)
				{
					if (frame.serverTick == *message.delta_from)
					{
						reference = &frame;
						break;
					}
				}
				if (!reference)
				{
					++m_MissingReferences;
					std::ostringstream row;
					row << "{\"type\":\"client_frame\",\"demo_tick\":" << demoTick
						<< ",\"server_tick\":" << serverTick
						<< ",\"delta_from\":" << *message.delta_from
						<< ",\"applied\":false,\"reason\":\"missing_reference\",\"retained_frames\":" << retainedBefore << "}";
					writeRecord(row.str());
					return;
				}
			}

			const bool hasReference = reference != nullptr;
			const int referenceDemoTick = hasReference ? reference->demoTick : -1;
			const EntityBits referenceBits = hasReference ? reference->transmitEntities : EntityBits{};
			int deleteTrailerCount = 0;
			const std::vector<FrameEntityUpdate> updates =
				DecodeFrameEntityUpdates(state, message, deleteTrailerCount);

			EntityBits transmit = referenceBits;
			EntityBits touched;

			int enters = 0;
			int deltas = 0;
			int leaves = 0;
			int deletes = 0;
			int deltaReferenceConflicts = 0;
			int deletionConflicts = 0;

			for (const FrameEntityUpdate &update : updates)
			{
				const std::size_t index = static_cast<std::size_t>(update.index);
				switch (update.kind)
				{
				case FrameEntityUpdate::Kind::Enter:
					transmit.set(index);
					touched.set(index);
					++enters;
					break;
				case FrameEntityUpdate::Kind::Delta:
					if (!hasReference || !referenceBits.test(index))
						++deltaReferenceConflicts;
					transmit.set(index);
					touched.set(index);
					++deltas;
					break;
				case FrameEntityUpdate::Kind::Leave:
					transmit.reset(index);
					touched.set(index);
					++leaves;
					break;
				case FrameEntityUpdate::Kind::Delete:
					transmit.reset(index);
					touched.set(index);
					++deletes;
					break;
				case FrameEntityUpdate::Kind::DeleteTrailer:
					// ReadDeletions asserts these entities are absent from
					// the new frame's transmit_entity bit vector.
					if (transmit.test(index))
						++deletionConflicts;
					break;
				}
			}

			std::size_t preserved = 0;
			if (hasReference)
			{
				for (int i = 0; i < tfdemo::kMaxEdicts; ++i)
				{
					const std::size_t index = static_cast<std::size_t>(i);
					if (referenceBits.test(index) && !touched.test(index))
						++preserved;
				}
			}

			// CL_ProcessPacketEntities calls DeleteClientFrames(delta_from)
			// after processing: remove strictly older frames, retain the
			// reference and newer frames. A full update clears the history.
			if (message.delta_from)
			{
				const tfdemo::ServerTick deltaFrom = *message.delta_from;
				m_Frames.erase(std::remove_if(m_Frames.begin(), m_Frames.end(),
					[deltaFrom](const Frame &frame) { return frame.serverTick < deltaFrom; }), m_Frames.end());
			}
			else
			{
				m_Frames.clear();
			}

			Frame frame;
			frame.serverTick = serverTick;
			frame.demoTick = demoTick;
			frame.transmitEntities = transmit;
			frame.lastEntity = LastEntity(transmit);
			m_Frames.push_back(frame);
			++m_ProcessedFrames;
			m_MaxRetainedFrames = (std::max)(m_MaxRetainedFrames, m_Frames.size());
			m_DeleteTrailerConflicts += static_cast<std::uint64_t>(deletionConflicts);
			m_DeltaReferenceConflicts += static_cast<std::uint64_t>(deltaReferenceConflicts);

			std::ostringstream row;
			row << "{\"type\":\"client_frame\""
				<< ",\"demo_tick\":" << demoTick
				<< ",\"server_tick\":" << serverTick
				<< ",\"delta_from\":";
			if (message.delta_from) row << *message.delta_from;
			else row << "null";
			row << ",\"applied\":true"
				<< ",\"reference_demo_tick\":";
			if (hasReference) row << referenceDemoTick;
			else row << "null";
			row << ",\"reference_age\":";
			if (message.delta_from) row << (static_cast<std::int64_t>(serverTick) - *message.delta_from);
			else row << "null";
			row << ",\"updated_entries\":" << message.updated_entries
				<< ",\"entity_operations\":" << (enters + deltas + leaves + deletes)
				<< ",\"enter_updates\":" << enters
				<< ",\"delta_updates\":" << deltas
				<< ",\"leave_updates\":" << leaves
				<< ",\"delete_updates\":" << deletes
				<< ",\"delete_trailer_entries\":" << deleteTrailerCount
				<< ",\"delta_reference_conflicts\":" << deltaReferenceConflicts
				<< ",\"deletion_conflicts\":" << deletionConflicts
				<< ",\"preserved_entities\":" << preserved
				<< ",\"transmit_entity_count\":" << transmit.count()
				<< ",\"last_entity\":" << frame.lastEntity
				<< ",\"transmit_hash\":\"";
			{
				std::ostringstream hash;
				hash << std::hex << std::setw(16) << std::setfill('0') << HashBits(transmit);
				row << hash.str();
			}
			row << "\""
				<< ",\"retained_frames_before\":" << retainedBefore
				<< ",\"retained_frames_after\":" << m_Frames.size()
				<< ",\"max_retained_frames\":" << m_MaxRetainedFrames
				<< "}";
			writeRecord(row.str());
		}

		std::string SummaryJson() const
		{
			std::ostringstream row;
			row << "{\"processed_frames\":" << m_ProcessedFrames
				<< ",\"missing_references\":" << m_MissingReferences
				<< ",\"self_references\":" << m_SelfReferences
				<< ",\"delta_reference_conflicts\":" << m_DeltaReferenceConflicts
				<< ",\"delete_trailer_conflicts\":" << m_DeleteTrailerConflicts
				<< ",\"max_retained_frames\":" << m_MaxRetainedFrames
				<< ",\"retained_frames_at_end\":" << m_Frames.size() << "}";
			return row.str();
		}

	private:
		std::vector<Frame> m_Frames;
		std::uint64_t m_ProcessedFrames = 0;
		std::uint64_t m_MissingReferences = 0;
		std::uint64_t m_SelfReferences = 0;
		std::uint64_t m_DeleteTrailerConflicts = 0;
		std::uint64_t m_DeltaReferenceConflicts = 0;
		std::size_t m_MaxRetainedFrames = 0;
	};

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
		std::atomic<int> liveTick{ -1 };
		std::atomic<int> totalTicks{ -1 };
		std::atomic<bool> livePaused{ false };
		std::atomic<bool> liveSkipping{ false };
		std::atomic<int> parserTick{ -1 };
		std::atomic<std::uint64_t> packets{ 0 };
		std::atomic<std::uint64_t> messages{ 0 };
		std::atomic<std::uint64_t> entityChanges{ 0 };
		std::atomic<std::uint64_t> parserBytes{ 0 };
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
		ParserTraceHandler(JsonlWriter &writer, JsonlWriter &frameWriter, ObserverShared &shared)
			: m_Writer(writer), m_FrameWriter(frameWriter), m_Shared(shared) {}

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
			m_Shared.parserTick.store(packet.tick, std::memory_order_relaxed);
			m_Shared.packets.fetch_add(1, std::memory_order_relaxed);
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

			const auto *packetEntities = std::get_if<tfdemo::PacketEntitiesMessage>(&message);
			if (packetEntities)
			{
				row << ",\"delta_from\":";
				if (packetEntities->delta_from) row << *packetEntities->delta_from;
				else row << "null";
				row << ",\"baseline\":" << packetEntities->baseline
					<< ",\"updated_entries\":" << packetEntities->updated_entries
					<< ",\"update_baseline\":" << (packetEntities->update_baseline ? "true" : "false");
			}
			row << "}";
			Record(row.str());

			if (packetEntities)
			{
				m_FrameHistory.Process(state, *packetEntities,
					[this](const std::string &frameRow) { RecordFrame(frameRow); });
			}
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
			if (m_Shared.cancel.load(std::memory_order_relaxed))
				throw TraceStop("cancelled");
			if (!m_Writer.Write(row))
				m_ParserTraceTruncated = true;
			m_Shared.parserBytes.store(m_Writer.Bytes(), std::memory_order_relaxed);
		}

		void RecordFrame(const std::string &row)
		{
			if (m_Shared.cancel.load(std::memory_order_relaxed))
				throw TraceStop("cancelled");
			if (!m_FrameWriter.Write(row))
				throw TraceStop("frame_trace_limit_or_write_error");
		}

	public:
		void WriteFrameSummary()
		{
			std::ostringstream row;
			row << "{\"type\":\"client_frame_history_summary\""
				<< ",\"parser_trace_truncated\":" << (m_ParserTraceTruncated ? "true" : "false")
				<< ",\"history\":" << m_FrameHistory.SummaryJson() << "}";
			// Summary is best-effort if the frame trace itself reached its cap.
			m_FrameWriter.Write(row.str());
		}

	private:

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
		JsonlWriter &m_FrameWriter;
		ObserverShared &m_Shared;
		ClientFrameHistory m_FrameHistory;
		bool m_ParserTraceTruncated = false;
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
			const std::string framePath = outputBase + ".frames.jsonl";
			std::unique_ptr<JsonlWriter> engineWriter(new JsonlWriter(enginePath, kEngineTraceLimit));
			if (!engineWriter->IsOpen())
			{
				Tier0_Warning("mirv_scrub_001: could not create engine trace: %s\n", enginePath.c_str());
				return false;
			}

			m_Shared.cancel.store(false);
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
				m_FramePath = framePath;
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
				<< ",\"frame_trace_limit_bytes\":" << kFrameTraceLimit
				<< ",\"engine_trace_limit_bytes\":" << kEngineTraceLimit
				<< ",\"max_demo_input_bytes\":" << kMaxDemoBytes
				<< ",\"parser_mode\":\"independent_full_demo_file_parse\"}";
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
				m_Worker = std::thread([this, demoPath, parserPath, framePath]() { RunParser(demoPath, parserPath, framePath); });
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

			Tier0_Msg("mirv_scrub_001: read-only observer started.\n  Parser: %s\n  Frames: %s\n  Engine: %s\n",
				parserPath.c_str(), framePath.c_str(), enginePath.c_str());
			return true;
		}

		void OnEngineFrame(bool playing, int tick, int totalTicks, bool paused, bool skipping)
		{
			if (!m_Active.load(std::memory_order_relaxed))
				return;

			m_Shared.liveTick.store(tick, std::memory_order_relaxed);
			m_Shared.totalTicks.store(totalTicks, std::memory_order_relaxed);
			m_Shared.livePaused.store(paused, std::memory_order_relaxed);
			m_Shared.liveSkipping.store(skipping, std::memory_order_relaxed);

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
			std::string parserPath, enginePath, framePath, result;
			{
				std::lock_guard<std::mutex> lock(m_StatusMutex);
				parserPath = m_ParserPath;
				enginePath = m_EnginePath;
				framePath = m_FramePath;
				result = m_ParserResult;
			}

			Tier0_Msg(
				"mirv_scrub_001 status:\n"
				"  observer: %s\n"
				"  parser: %s (tick %i, packets %llu, messages %llu, entity changes %llu, %llu bytes)\n"
				"  engine: tick %i / %i, paused %s, skipping %s (%llu rows)\n"
				"  result: %s\n  parser file: %s\n  frames file: %s\n  engine file: %s\n",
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
				result.c_str(), parserPath.c_str(), framePath.c_str(), enginePath.c_str());
		}

		void Stop()
		{
			const bool hadSession = m_Active.exchange(false);
			m_Shared.cancel.store(true);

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
		void RunParser(const std::string &demoPath, const std::string &parserPath, const std::string &framePath)
		{
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
			JsonlWriter writer(parserPath, kParserTraceLimit);
			JsonlWriter frameWriter(framePath, kFrameTraceLimit);
			if (!writer.IsOpen())
			{
				SetParserResult("could_not_create_parser_trace");
				m_ParserDone.store(true);
				return;
			}
			if (!frameWriter.IsOpen())
			{
				SetParserResult("could_not_create_frame_trace");
				writer.Close();
				m_ParserDone.store(true);
				return;
			}

			std::unique_ptr<ParserTraceHandler> handler;
			try
			{
				tfdemo::DemoFile demo = OpenDemoBounded(demoPath);
				tfdemo::ParseOptions options;
				options.entities = true;
				options.temp_entities = true;
				options.sounds = true;

				tfdemo::DemoParser parser(std::move(demo), options);
				handler.reset(new ParserTraceHandler(writer, frameWriter, m_Shared));
				while (parser.step(*handler))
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

			if (handler) handler->WriteFrameSummary();
			m_Shared.parserBytes.store(writer.Bytes(), std::memory_order_relaxed);
			writer.Close();
			frameWriter.Close();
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
		std::string m_FramePath;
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
			"The parser reads the complete demo independently; it is not a live packet hook.\n");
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
