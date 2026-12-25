#include "stdafx.h"
#include "Scrub001Observer.h"

#include <tfdemo/parser.hpp>
#include <tfdemo/prop.hpp>
#include <tf2/sdk_src/public/dt_recv.h>
#include <tf2/sdk_src/public/demofile/demoformat.h>
#include <tf2/sdk_src/public/tier1/utlbuffer.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstddef>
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
#include "addresses.h"
#include <unordered_map>
#include <map>
#include <set>
#include <shared/binutils.h>

extern WrpVEngineClient * g_VEngineClient;

namespace
{
	constexpr std::uint64_t kParserTraceLimit = 64ull * 1024ull * 1024ull;
	constexpr std::uint64_t kEngineTraceLimit = 16ull * 1024ull * 1024ull;
	constexpr std::uint64_t kFrameTraceLimit = 8ull * 1024ull * 1024ull;
	constexpr std::uint64_t kLiveTraceLimit = 32ull * 1024ull * 1024ull;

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
	struct ExpectedFrameMetadata
	{
		bool applied = false;
		int demoTick = -1;
		int serverTick = -1;
		int lastEntity = 0;
		int transmitCount = 0;
		std::uint64_t transmitHash = 0;
		std::vector<int> retainedTicks;
	};

	std::uint64_t FrameKey(int demoTick, int serverTick)
	{
		return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(demoTick)) << 32)
			| static_cast<std::uint32_t>(serverTick);
	}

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
			const std::function<void(const std::string &)> &writeRecord, ExpectedFrameMetadata *expected)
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
			const std::uint64_t transmitHash = HashBits(transmit);
			row << "\""
				<< ",\"retained_frames_before\":" << retainedBefore
				<< ",\"retained_frames_after\":" << m_Frames.size()
				<< ",\"max_retained_frames\":" << m_MaxRetainedFrames
				<< ",\"retained_ticks\":[";
			for (std::size_t i = 0; i < m_Frames.size(); ++i)
			{
				if (i) row << ",";
				row << m_Frames[i].serverTick;
			}
			row << "]}";
			writeRecord(row.str());

			if (expected)
			{
				expected->applied = true;
				expected->demoTick = static_cast<int>(demoTick);
				expected->serverTick = static_cast<int>(serverTick);
				expected->lastEntity = frame.lastEntity;
				expected->transmitCount = static_cast<int>(transmit.count());
				expected->transmitHash = transmitHash;
				expected->retainedTicks.reserve(m_Frames.size());
				for (const Frame &item : m_Frames) expected->retainedTicks.push_back(static_cast<int>(item.serverTick));
			}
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
		std::mutex expectedMutex;
		std::unordered_map<std::uint64_t, ExpectedFrameMetadata> expectedFrames;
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


	bool IsReadableMemory(const void *address, std::size_t size)
	{
		if (!address || !size) return false;
		const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(address);
		if (begin > (std::numeric_limits<std::uintptr_t>::max)() - size) return false;
		const std::uintptr_t end = begin + size;
		std::uintptr_t current = begin;
		while (current < end)
		{
			MEMORY_BASIC_INFORMATION info{};
			if (!VirtualQuery(reinterpret_cast<const void *>(current), &info, sizeof(info))) return false;
			if (info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD)) return false;
			const DWORD protection = info.Protect & 0xff;
			if (protection == PAGE_NOACCESS || protection == PAGE_EXECUTE) return false;
			const std::uintptr_t regionEnd = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
			if (regionEnd <= current) return false;
			current = (std::min)(end, regionEnd);
		}
		return true;
	}


	bool IsWritableMemory(const void *address, std::size_t size)
	{
		if (!IsReadableMemory(address, size)) return false;
		const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(address);
		const std::uintptr_t end = begin + size;
		std::uintptr_t current = begin;
		while (current < end)
		{
			MEMORY_BASIC_INFORMATION info{};
			if (!VirtualQuery(reinterpret_cast<const void *>(current), &info, sizeof(info))) return false;
			const DWORD protection = info.Protect & 0xff;
			if (protection != PAGE_READWRITE && protection != PAGE_WRITECOPY &&
				protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY)
				return false;
			const std::uintptr_t regionEnd = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
			if (regionEnd <= current) return false;
			current = (std::min)(end, regionEnd);
		}
		return true;
	}

	template<class T>
	bool SafeRead(std::uintptr_t address, T &value)
	{
		if (!IsReadableMemory(reinterpret_cast<const void *>(address), sizeof(T))) return false;
		std::memcpy(&value, reinterpret_cast<const void *>(address), sizeof(T));
		return true;
	}

	bool ReadSmallCString(const char *value, std::string &result, std::size_t maxLength = 128)
	{
		result.clear();
		if (!value) return false;
		for (std::size_t i = 0; i < maxLength; ++i)
		{
			char ch = 0;
			if (!SafeRead(reinterpret_cast<std::uintptr_t>(value) + i, ch)) return false;
			if (!ch) return true;
			result.push_back(ch);
		}
		return false;
	}

	std::uintptr_t ResolveRttiReference(HMODULE module, std::uint32_t reference)
	{
#ifdef _WIN64
		return reinterpret_cast<std::uintptr_t>(module) + reference;
#else
		(void)module;
		return static_cast<std::uintptr_t>(reference);
#endif
	}

	struct LiveFrameMetadata
	{
		int demoTick = -1;
		int serverTick = -1;
		int lastEntity = 0;
		int transmitCount = 0;
		std::uint64_t transmitHash = 0;
		int managerCount = 0;
		std::uintptr_t lastFrameAddress = 0;
		std::vector<int> retainedTicks;
	};

	class ClientFrameManagerProbe
	{
	public:
		bool Initialize(std::string &error)
		{
			m_Engine = GetModuleHandleA("engine.dll");
			if (!m_Engine) { error = "engine.dll is not loaded"; return false; }

			m_ClientStateVtable = Afx::BinUtils::FindClassVtable(m_Engine, ".?AVCClientState@@", 0, 0);
			if (!m_ClientStateVtable) { error = "CClientState RTTI/vtable was not found"; return false; }

			std::uintptr_t completeObjectLocator = 0;
			if (!SafeRead(m_ClientStateVtable - sizeof(std::uintptr_t), completeObjectLocator) || !completeObjectLocator)
				{ error = "CClientState complete-object locator is unreadable"; return false; }

			std::uint32_t signature = 0, hierarchyReference = 0;
			// pClassDescriptor is the fifth DWORD in both COL layouts (+16).
			// The reference is an image-relative RVA on x64 and an absolute
			// pointer on x86; ResolveRttiReference handles that distinction.
			constexpr std::uintptr_t hierarchyReferenceOffset = 16;
			if (!SafeRead(completeObjectLocator, signature) ||
				!SafeRead(completeObjectLocator + hierarchyReferenceOffset, hierarchyReference))
				{ error = "CClientState RTTI header is unreadable"; return false; }
#ifdef _WIN64
			if (signature != 1) { error = "unexpected x64 RTTI complete-object-locator signature"; return false; }
#else
			if (signature != 0) { error = "unexpected x86 RTTI complete-object-locator signature"; return false; }
#endif
			const std::uintptr_t hierarchy = ResolveRttiReference(m_Engine, hierarchyReference);
			std::uint32_t baseCount = 0, baseArrayReference = 0;
			if (!SafeRead(hierarchy + 8, baseCount) || !SafeRead(hierarchy + 12, baseArrayReference) ||
				!baseCount || baseCount > 128)
				{ error = "CClientState base-class hierarchy is invalid"; return false; }
			const std::uintptr_t baseArray = ResolveRttiReference(m_Engine, baseArrayReference);

			bool foundManager = false;
			for (std::uint32_t i = 0; i < baseCount; ++i)
			{
				std::uint32_t descriptorReference = 0;
				if (!SafeRead(baseArray + i * sizeof(std::uint32_t), descriptorReference))
					{ error = "CClientState base-class array is unreadable"; return false; }
				const std::uintptr_t descriptor = ResolveRttiReference(m_Engine, descriptorReference);
				std::uint32_t typeReference = 0;
				int memberDisplacement = 0, vbtableDisplacement = 0;
				if (!SafeRead(descriptor, typeReference) ||
					!SafeRead(descriptor + 8, memberDisplacement) ||
					!SafeRead(descriptor + 12, vbtableDisplacement))
					{ error = "CClientState base-class descriptor is unreadable"; return false; }
				const std::uintptr_t typeDescriptor = ResolveRttiReference(m_Engine, typeReference);
				std::string typeName;
				if (!ReadSmallCString(reinterpret_cast<const char *>(typeDescriptor + 2 * sizeof(void *)), typeName))
					continue;
				if (typeName == ".?AVCClientFrameManager@@" && vbtableDisplacement == -1 && memberDisplacement >= 0)
				{
					m_ManagerOffset = static_cast<std::size_t>(memberDisplacement);
					foundManager = true;
					break;
				}
			}
			if (!foundManager) { error = "CClientFrameManager base offset was not found in CClientState RTTI"; return false; }
			m_ManagerVtable = Afx::BinUtils::FindClassVtable(m_Engine, ".?AVCClientState@@", 0, static_cast<DWORD>(m_ManagerOffset));
			if (!m_ManagerVtable) { error = "CClientFrameManager secondary vtable was not found"; return false; }

			std::vector<std::uintptr_t> candidates;
			Afx::BinUtils::ImageSectionsReader sections(m_Engine);
			while (!sections.Eof())
			{
				PIMAGE_SECTION_HEADER section = sections.Get();
				if (section && (section->Characteristics & IMAGE_SCN_MEM_WRITE))
				{
					const Afx::BinUtils::MemRange range = sections.GetMemRange();
					Afx::BinUtils::MemRange remaining = range;
					while (remaining.Start < remaining.End)
					{
						const Afx::BinUtils::MemRange hit = Afx::BinUtils::FindBytes(
							remaining, reinterpret_cast<const char *>(&m_ClientStateVtable), sizeof(m_ClientStateVtable));
						if (hit.IsEmpty()) break;
						const std::uintptr_t candidate = hit.Start;
						std::uintptr_t managerVtable = 0;
						if (SafeRead(candidate, managerVtable) && managerVtable == m_ClientStateVtable &&
							ValidateManager(candidate + m_ManagerOffset))
							candidates.push_back(candidate);
						remaining.Start = hit.Start + 1;
					}
				}
				sections.Next();
			}
			if (candidates.empty()) { error = "could not locate a validated CClientState instance in engine writable data"; return false; }
			if (candidates.size() > 1) { error = "multiple CClientState instances passed frame-manager validation; refusing ambiguous selection"; return false; }
			m_ClientState = candidates.front();
			m_ManagerAddress = m_ClientState + m_ManagerOffset;
			m_Ready = true;
			return true;
		}

		bool Ready() const { return m_Ready; }
		std::uintptr_t ManagerAddress() const { return m_ManagerAddress; }
		std::uintptr_t ClientStateAddress() const { return m_ClientState; }

		bool Capture(LiveFrameMetadata &result, std::string &error) const
		{
			if (!m_Ready) { error = "CClientState probe is not initialized"; return false; }
			if (!ReadManagerSnapshot(m_ClientState + m_ManagerOffset, result, error)) return false;
			return true;
		}

	private:
		bool ValidateManager(std::uintptr_t manager) const
		{
			std::uintptr_t vtable = 0, head = 0, tail = 0;
			int count = -1;
			const std::size_t pointerSize = sizeof(void *);
			if (!SafeRead(manager, vtable) || vtable != m_ManagerVtable ||
				!SafeRead(manager + pointerSize, head) ||
				!SafeRead(manager + 2 * pointerSize, tail) ||
				!SafeRead(manager + 3 * pointerSize, count) || count < 0 || count > 512)
				return false;
			if (count == 0) return !head && !tail;
			if (!head || !tail) return false;
			const std::size_t nextOffset = 256 + 8 + 3 * pointerSize;
			std::uintptr_t current = head, last = 0;
			for (int i = 0; i < count; ++i)
			{
				if (!IsReadableMemory(reinterpret_cast<const void *>(current), nextOffset + pointerSize)) return false;
				int tick = 0;
				std::uintptr_t next = 0;
				if (!SafeRead(current + pointerSize + 4, tick) || tick <= 0 ||
					!SafeRead(current + nextOffset, next)) return false;
				last = current;
				current = next;
				if (i + 1 < count && !current) return false;
			}
			return last == tail && current == 0;
		}

		bool ReadManagerSnapshot(std::uintptr_t manager, LiveFrameMetadata &result, std::string &error) const
		{
			std::uintptr_t vtable = 0, head = 0, tail = 0;
			int count = -1;
			const std::size_t pointerSize = sizeof(void *);
			if (!SafeRead(manager, vtable) || vtable != m_ManagerVtable ||
				!SafeRead(manager + pointerSize, head) ||
				!SafeRead(manager + 2 * pointerSize, tail) ||
				!SafeRead(manager + 3 * pointerSize, count) || count < 0 || count > 512)
				{ error = "live CClientFrameManager header failed validation"; return false; }
			if (!count)
			{
				if (head || tail) { error = "empty live frame manager has non-null list pointers"; return false; }
				result.managerCount = 0;
				result.retainedTicks.clear();
				error = "client frame manager is empty at FRAME_NET_UPDATE_END";
				return false;
			}
			if (!head || !tail) { error = "non-empty live frame manager has null list pointers"; return false; }

			const std::size_t frameBitsOffset = pointerSize + 8;
			const std::size_t nextOffset = 256 + 8 + 3 * pointerSize;
			std::uintptr_t current = head, last = 0;
			result.retainedTicks.clear();
			result.managerCount = count;
			for (int i = 0; i < count; ++i)
			{
				if (!IsReadableMemory(reinterpret_cast<const void *>(current), nextOffset + pointerSize))
					{ error = "live CClientFrame object is unreadable"; return false; }
				int lastEntity = 0, tick = 0;
				std::uintptr_t next = 0;
				std::uint8_t bits[256];
				if (!SafeRead(current + pointerSize, lastEntity) ||
					!SafeRead(current + pointerSize + 4, tick) ||
					!SafeRead(current + nextOffset, next) ||
					!IsReadableMemory(reinterpret_cast<const void *>(current + frameBitsOffset), sizeof(bits)))
					{ error = "live CClientFrame fields are unreadable"; return false; }
				if (tick <= 0 || lastEntity < 0 || lastEntity >= 2048)
					{ error = "live CClientFrame tick or last_entity is outside expected bounds"; return false; }
				std::memcpy(bits, reinterpret_cast<const void *>(current + frameBitsOffset), sizeof(bits));
				if (i == count - 1)
				{
					result.serverTick = tick;
					result.lastFrameAddress = current;
					result.lastEntity = lastEntity;
					std::uint64_t hash = 14695981039346656037ull;
					int bitCount = 0;
					for (std::uint8_t byte : bits)
					{
						hash ^= byte;
						hash *= 1099511628211ull;
						unsigned value = byte;
						while (value) { value &= value - 1; ++bitCount; }
					}
					result.transmitHash = hash;
					result.transmitCount = bitCount;
			}
				result.retainedTicks.push_back(tick);
				last = current;
				current = next;
				if (i + 1 < count && !current) { error = "live CClientFrame list ended before manager count"; return false; }
			}
			if (last != tail || current != 0) { error = "live CClientFrame list length/tail disagrees with manager header"; return false; }
			return true;
		}

		HMODULE m_Engine = nullptr;
		std::uintptr_t m_ClientStateVtable = 0;
		std::uintptr_t m_ManagerVtable = 0;
		std::uintptr_t m_ClientState = 0;
		std::uintptr_t m_ManagerAddress = 0;
		std::size_t m_ManagerOffset = 0;
		bool m_Ready = false;
	};

	struct CBaseHandleProbe { std::uintptr_t value = 0; };

	struct ClientClassProbe
	{
		void *createFn;
		void *createEventFn;
		const char *networkName;
		void *recvTable;
		void *next;
		int classId;
	};

	class IClientNetworkableProbe
	{
	public:
		virtual void *GetIClientUnknown() = 0;
		virtual void Release() = 0;
		virtual ClientClassProbe *GetClientClass() = 0;
		virtual void NotifyShouldTransmit(int state) = 0;
		virtual void OnPreDataChanged(int updateType) = 0;
		virtual void OnDataChanged(int updateType) = 0;
		virtual void PreDataUpdate(int updateType) = 0;
		virtual void PostDataUpdate(int updateType) = 0;
		virtual bool IsDormant() = 0;
		virtual int entindex() const = 0;
		virtual void ReceiveMessage(int classId, void *message) = 0;
		virtual void *GetDataTableBasePtr() = 0;
		virtual void SetDestroyedOnRecreateEntities() = 0;
	};

	class IClientEntityListProbe
	{
	public:
		virtual IClientNetworkableProbe *GetClientNetworkable(int entnum) = 0;
		virtual IClientNetworkableProbe *GetClientNetworkableFromHandle(CBaseHandleProbe handle) = 0;
		virtual void *GetClientUnknownFromHandle(CBaseHandleProbe handle) = 0;
		virtual void *GetClientEntity(int entnum) = 0;
		virtual void *GetClientEntityFromHandle(CBaseHandleProbe handle) = 0;
		virtual int NumberOfEntities(bool includeNonNetworkable) = 0;
		virtual int GetHighestEntityIndex() = 0;
		virtual void SetMaxEntities(int maxents) = 0;
		virtual int GetMaxEntities() = 0;
	};

	struct EntityInventorySnapshot
	{
		bool sampled = false;
		bool available = false;
		int networkableEntities = 0;
		int observedNetworkables = 0;
		int dormantEntities = 0;
		int highestEntityIndex = -1;
		int entitiesWithDataTableBase = 0;
		bool serialNumbersCaptured = false;
		std::uint64_t identityFingerprint = 14695981039346656037ull;
		std::map<int, int> classIdCounts;
		std::map<std::string, int> classCounts;
	};

	class ClientEntityInventoryProbe
	{
	public:
		bool Ready() const { return m_EntityList != nullptr; }
		IClientEntityListProbe *EntityList() const { return m_EntityList; }

		void Initialize()
		{
			HMODULE client = GetModuleHandleA("client.dll");
			if (!client) return;
			using CreateInterfaceFn = void *(__cdecl *)(const char *, int *);
			CreateInterfaceFn createInterface = reinterpret_cast<CreateInterfaceFn>(GetProcAddress(client, "CreateInterface"));
			if (!createInterface) return;
			m_EntityList = reinterpret_cast<IClientEntityListProbe *>(createInterface("VClientEntityList003", nullptr));
		}

		EntityInventorySnapshot Capture() const
		{
			EntityInventorySnapshot result;
			result.sampled = true;
			if (!m_EntityList || !IsReadableMemory(m_EntityList, sizeof(void *))) return result;
			result.available = true;
			result.networkableEntities = m_EntityList->NumberOfEntities(false);
			result.highestEntityIndex = m_EntityList->GetHighestEntityIndex();
			if (result.highestEntityIndex < 0 || result.highestEntityIndex >= 2048)
				{ result.highestEntityIndex = -1; return result; }
			for (int index = 0; index <= result.highestEntityIndex; ++index)
			{
				IClientNetworkableProbe *entity = m_EntityList->GetClientNetworkable(index);
				if (!entity) continue;
				if (!IsReadableMemory(entity, sizeof(void *))) continue;
				++result.observedNetworkables;
				const bool dormant = entity->IsDormant();
				if (dormant) ++result.dormantEntities;
				ClientClassProbe *clientClass = entity->GetClientClass();
				int classId = -1;
				std::string className = "unknown";
				if (clientClass && IsReadableMemory(clientClass, sizeof(ClientClassProbe)))
				{
					SafeRead(reinterpret_cast<std::uintptr_t>(clientClass) + offsetof(ClientClassProbe, classId), classId);
					const char *name = nullptr;
					if (SafeRead(reinterpret_cast<std::uintptr_t>(clientClass) + offsetof(ClientClassProbe, networkName), name))
						ReadSmallCString(name, className, 96);
				}
				++result.classIdCounts[classId];
				++result.classCounts[className];
				const int actualIndex = entity->entindex();
				if (entity->GetDataTableBasePtr()) ++result.entitiesWithDataTableBase;
				const std::uint32_t values[] = { static_cast<std::uint32_t>(actualIndex), static_cast<std::uint32_t>(classId), dormant ? 1u : 0u };
				for (std::uint32_t value : values)
				{
					for (int b = 0; b < 4; ++b)
					{
						result.identityFingerprint ^= static_cast<std::uint8_t>(value >> (b * 8));
						result.identityFingerprint *= 1099511628211ull;
					}
				}
			}
			return result;
		}

	private:
		IClientEntityListProbe *m_EntityList = nullptr;
	};


	struct IHandleEntityProbe
	{
		virtual ~IHandleEntityProbe() {}
		virtual void SetRefEHandle(const std::uintptr_t &handle) = 0;
		virtual const std::uintptr_t &GetRefEHandle() const = 0;
	};

	struct CheckpointFrame
	{
		int tick = 0;
		int lastEntity = 0;
		std::array<std::uint8_t, 256> transmitBits{};
	};

	struct CheckpointProperty
	{
		std::vector<const RecvProp *> tablePath;
		const RecvProp *prop = nullptr;
		int leafOffset = 0;
		int elementIndex = 0;
		int type = -1;
		std::vector<std::uint8_t> value;
	};

	struct CheckpointEntity
	{
		int entityIndex = -1;
		int classId = -1;
		std::uintptr_t handle = 0;
		const ClientClassProbe *clientClass = nullptr;
		RecvTable *recvTable = nullptr;
		std::vector<CheckpointProperty> properties;
		std::uint64_t fingerprint = 14695981039346656037ull;
		int unsupportedProperties = 0;
	};

	struct DemoFileProbeLayout
	{
		char fileName[MAX_OSPATH];
		demoheader_t header;
		CUtlBuffer *buffer;
		bool allowHeaderWrite;
		bool isStreamBuffer;
	};

	struct DemoPlayerPrefixProbeLayout
	{
		void *vtable;
		DemoFileProbeLayout file;
		int startTick;
		int previousTick;
	};

	class IDemoPlayerProbe
	{
	public:
		virtual ~IDemoPlayerProbe() {}
		virtual DemoFileProbeLayout *GetDemoFile() = 0;
		virtual int GetPlaybackStartTick() = 0;
		virtual int GetPlaybackTick() = 0;
		virtual int GetTotalTicks() = 0;
		virtual bool StartPlayback(const char *filename, bool asTimeDemo) = 0;
		virtual bool IsPlayingBack() = 0;
		virtual bool IsPlaybackPaused() = 0;
		virtual bool IsPlayingTimeDemo() = 0;
		virtual bool IsSkipping() = 0;
		virtual bool CanSkipBackwards() = 0;
		virtual void SetPlaybackTimeScale(float timescale) = 0;
		virtual float GetPlaybackTimeScale() = 0;
		virtual void PausePlayback(float seconds) = 0;
		virtual void SkipToTick(int tick, bool relative, bool pause) = 0;
		virtual void SetEndTick(int tick) = 0;
		virtual void ResumePlayback() = 0;
		virtual void StopPlayback() = 0;
		virtual void InterpolateViewpoint() = 0;
		virtual void *ReadPacket() = 0;
		virtual void ResetDemoInterpolation() = 0;
		virtual int GetProtocolVersion() = 0;
		virtual bool ShouldLoopDemos() = 0;
		virtual void OnLastDemoInLoopPlayed() = 0;
		virtual bool IsLoading() = 0;
	};

	struct DemoCursorCheckpoint
	{
		bool valid = false;
		std::uintptr_t playerAddress = 0;
		std::uintptr_t fileAddress = 0;
		std::uintptr_t bufferAddress = 0;
		int readPosition = -1;
		int bufferLength = -1;
		int playbackTick = -1;
		int previousTick = -1;
		std::string fileName;
	};

	class DemoPlaybackCursorProbe
	{
	public:
		bool Initialize(std::string &error)
		{
			if (m_Ready) return true;
			m_Engine = GetModuleHandleA("engine.dll");
			if (!m_Engine) { error = "engine.dll is not loaded for demo cursor probe"; return false; }
			m_PlayerVtable = Afx::BinUtils::FindClassVtable(m_Engine, ".?AVCDemoPlayer@@", 0, 0);
			if (!m_PlayerVtable) { error = "CDemoPlayer RTTI/vtable was not found"; return false; }

			std::vector<std::uintptr_t> candidates;
			Afx::BinUtils::ImageSectionsReader sections(m_Engine);
			while (!sections.Eof())
			{
				PIMAGE_SECTION_HEADER section = sections.Get();
				if (section && (section->Characteristics & IMAGE_SCN_MEM_WRITE))
				{
					const Afx::BinUtils::MemRange range = sections.GetMemRange();
					std::uintptr_t address = (range.Start + sizeof(void *) - 1) &
						~static_cast<std::uintptr_t>(sizeof(void *) - 1);
					while (address <= range.End && range.End - address >= sizeof(void *))
					{
						std::uintptr_t vtable = 0;
						if (SafeRead(address, vtable) && vtable == m_PlayerVtable &&
							IsReadableMemory(reinterpret_cast<const void *>(address), sizeof(DemoPlayerPrefixProbeLayout)))
						{
							auto *player = reinterpret_cast<IDemoPlayerProbe *>(address);
							if (player->IsPlayingBack() && !player->IsLoading())
							{
								DemoFileProbeLayout *file = player->GetDemoFile();
								if (file && IsReadableMemory(file, sizeof(DemoFileProbeLayout)) &&
									file->buffer && IsReadableMemory(file->buffer, sizeof(void *)))
									candidates.push_back(address);
							}
						}
						address += sizeof(void *);
					}
				}
				sections.Next();
			}

			if (candidates.empty()) { error = "could not locate an active CDemoPlayer with a readable demo buffer"; return false; }
			if (candidates.size() != 1) { error = "multiple active CDemoPlayer candidates found; refusing ambiguous selection"; return false; }
			m_PlayerAddress = candidates.front();
			m_Ready = true;
			return true;
		}

		bool Ready() const { return m_Ready; }

		bool Capture(DemoCursorCheckpoint &checkpoint, std::string &error) const
		{
			if (!m_Ready) { error = "demo cursor probe is not initialized"; return false; }
			auto *player = reinterpret_cast<IDemoPlayerProbe *>(m_PlayerAddress);
			if (!IsReadableMemory(reinterpret_cast<const void *>(m_PlayerAddress), sizeof(DemoPlayerPrefixProbeLayout)) ||
				!player->IsPlayingBack() || player->IsLoading() || !player->IsPlaybackPaused() ||
				player->IsSkipping() || player->IsPlayingTimeDemo())
			{
				error = "demo cursor checkpoint requires ordinary paused playback (not loading, skipping, or timedemo)";
				return false;
			}

			DemoFileProbeLayout *file = player->GetDemoFile();
			if (!file || !IsReadableMemory(file, sizeof(DemoFileProbeLayout)) || !file->buffer ||
				!IsReadableMemory(file->buffer, sizeof(void *)) || file->isStreamBuffer)
			{
				error = "active demo file/buffer is not a supported seekable file buffer";
				return false;
			}

			const int readPosition = file->buffer->TellGet();
			const int bufferLength = file->buffer->TellMaxPut();
			if (readPosition < 0 || bufferLength < 0 || readPosition > bufferLength)
			{
				error = "demo buffer read cursor is outside its valid range";
				return false;
			}

			checkpoint.valid = true;
			checkpoint.playerAddress = m_PlayerAddress;
			checkpoint.fileAddress = reinterpret_cast<std::uintptr_t>(file);
			checkpoint.bufferAddress = reinterpret_cast<std::uintptr_t>(file->buffer);
			checkpoint.readPosition = readPosition;
			checkpoint.bufferLength = bufferLength;
			checkpoint.playbackTick = player->GetPlaybackTick();
			checkpoint.fileName.clear();
			if (!ReadSmallCString(file->fileName, checkpoint.fileName, MAX_OSPATH))
			{
				error = "could not read the active demo filename";
				return false;
			}
			if (!SafeRead(m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, previousTick), checkpoint.previousTick))
			{
				error = "could not read the demo player's previous interpolation tick";
				return false;
			}
			return true;
		}


		bool ValidateRestore(const DemoCursorCheckpoint &checkpoint, std::string &error) const
		{
			if (!checkpoint.valid || !m_Ready || checkpoint.playerAddress != m_PlayerAddress)
			{
				error = "checkpoint demo-player identity is no longer valid";
				return false;
			}

			auto *player = reinterpret_cast<IDemoPlayerProbe *>(m_PlayerAddress);
			if (!player->IsPlayingBack() || player->IsLoading() || !player->IsPlaybackPaused() ||
				player->IsSkipping() || player->IsPlayingTimeDemo())
			{
				error = "demo must still be paused in ordinary playback before restoring a checkpoint";
				return false;
			}

			DemoFileProbeLayout *file = player->GetDemoFile();
			if (!file || reinterpret_cast<std::uintptr_t>(file) != checkpoint.fileAddress ||
				!file->buffer || reinterpret_cast<std::uintptr_t>(file->buffer) != checkpoint.bufferAddress ||
				file->isStreamBuffer)
			{
				error = "demo file or buffer changed since checkpoint capture";
				return false;
			}

			std::string currentName;
			if (!ReadSmallCString(file->fileName, currentName, MAX_OSPATH) ||
				currentName != checkpoint.fileName ||
				file->buffer->TellMaxPut() != checkpoint.bufferLength ||
				checkpoint.readPosition < 0 || checkpoint.readPosition >= checkpoint.bufferLength)
			{
				error = "demo file identity/length/cursor no longer matches the checkpoint";
				return false;
			}

			const std::uintptr_t startTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, startTick);
			const std::uintptr_t previousTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, previousTick);
			if (!IsWritableMemory(reinterpret_cast<const void *>(startTickAddress), sizeof(int)) ||
				!IsWritableMemory(reinterpret_cast<const void *>(previousTickAddress), sizeof(int)))
			{
				error = "demo playback clock fields are not writable";
				return false;
			}
			if (!IsWritableMemory(file->buffer, sizeof(void *) + 2 * sizeof(int)))
			{
				error = "demo buffer cursor storage is not writable";
				return false;
			}
			return true;
		}

		bool Restore(const DemoCursorCheckpoint &checkpoint, std::string &error) const
		{
			if (!ValidateRestore(checkpoint, error)) return false;

			auto *player = reinterpret_cast<IDemoPlayerProbe *>(m_PlayerAddress);
			DemoFileProbeLayout *file = player->GetDemoFile();

			const int hostTick = player->GetPlaybackTick() + player->GetPlaybackStartTick();
			const int newStartTick = hostTick - checkpoint.playbackTick;

			file->buffer->SeekGet(CUtlBuffer::SEEK_HEAD, checkpoint.readPosition);
			if (file->buffer->TellGet() != checkpoint.readPosition)
			{
				error = "failed to reposition the demo file reader";
				return false;
			}

			const std::uintptr_t startTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, startTick);
			const std::uintptr_t previousTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, previousTick);
			std::memcpy(reinterpret_cast<void *>(startTickAddress), &newStartTick, sizeof(newStartTick));
			std::memcpy(reinterpret_cast<void *>(previousTickAddress), &checkpoint.previousTick, sizeof(checkpoint.previousTick));
			player->ResetDemoInterpolation();
			player->PausePlayback(-1.0f);
			return true;
		}

