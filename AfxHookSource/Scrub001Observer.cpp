#include "stdafx.h"
#include "Scrub001Observer.h"

#include <tfdemo/parser.hpp>
#include <tfdemo/prop.hpp>
#include "Scrub001EngineAbi.h"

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


	std::string DescribeMemoryRegion(const void *address)
	{
		if (!address) return "address=null";
		MEMORY_BASIC_INFORMATION info{};
		if (!VirtualQuery(address, &info, sizeof(info))) return "VirtualQuery failed";
		std::ostringstream result;
		result << "region=0x" << std::hex << reinterpret_cast<std::uintptr_t>(info.BaseAddress)
			<< ", region_size=0x" << info.RegionSize
			<< ", state=0x" << info.State
			<< ", protect=0x" << info.Protect
			<< ", type=0x" << info.Type
			<< ", allocation_base=0x" << reinterpret_cast<std::uintptr_t>(info.AllocationBase);
		return result.str();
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

	bool IsExecutableMemory(const void *address)
	{
		if (!address) return false;
		MEMORY_BASIC_INFORMATION info{};
		if (!VirtualQuery(address, &info, sizeof(info)) || info.State != MEM_COMMIT ||
			(info.Protect & PAGE_GUARD)) return false;
		const DWORD protection = info.Protect & 0xff;
		return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
			protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
	}

	bool HasExecutableGetOverflowCallback(const CUtlBuffer *buffer)
	{
		if (!buffer || !buffer->m_GetOverflowFunc) return false;
		CUtlBuffer::UtlBufferOverflowFunc_t callback = buffer->m_GetOverflowFunc;
		std::uintptr_t address = 0;
		static_assert(sizeof(callback) == sizeof(address),
			"unexpected CUtlBuffer get-overflow callback representation");
		std::memcpy(&address, &callback, sizeof(address));
		if (!IsExecutableMemory(reinterpret_cast<const void *>(address))) return false;
		HMODULE owner = nullptr;
		if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
			GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCSTR>(address), &owner))
			return false;
		return owner == GetModuleHandleA("engine.dll");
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

	struct PeBuildFingerprint
	{
		std::uint32_t timeDateStamp;
		std::uint32_t sizeOfImage;
	};

	bool ReadPeBuildFingerprint(HMODULE module, PeBuildFingerprint &fingerprint, std::string &error)
	{
		if (!module)
		{
			error = "required module is not loaded";
			return false;
		}
		const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(module);
		IMAGE_DOS_HEADER dos{};
		if (!SafeRead(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
			dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000)
		{
			error = "module has an invalid DOS header";
			return false;
		}
		const std::uintptr_t ntAddress = base + static_cast<std::uintptr_t>(dos.e_lfanew);
		DWORD signature = 0;
		IMAGE_FILE_HEADER fileHeader{};
		IMAGE_OPTIONAL_HEADER64 optionalHeader{};
		if (!SafeRead(ntAddress, signature) || signature != IMAGE_NT_SIGNATURE ||
			!SafeRead(ntAddress + sizeof(DWORD), fileHeader) ||
			!SafeRead(ntAddress + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER), optionalHeader))
		{
			error = "module PE headers are unreadable";
			return false;
		}
		if (fileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
			optionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
			optionalHeader.SizeOfImage == 0)
		{
			error = "module is not the expected x64 PE image";
			return false;
		}
		fingerprint.timeDateStamp = fileHeader.TimeDateStamp;
		fingerprint.sizeOfImage = optionalHeader.SizeOfImage;
		return true;
	}

	bool ValidateVtableEntry(HMODULE module, std::uint32_t imageSize,
		std::uintptr_t vtableRva, std::size_t slot, std::uintptr_t functionRva,
		const char *description, std::string &error)
	{
		const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(module);
		const std::uint64_t entryOffset = static_cast<std::uint64_t>(vtableRva) +
			static_cast<std::uint64_t>(slot) * sizeof(void *);
		if (entryOffset + sizeof(void *) > imageSize || functionRva >= imageSize)
		{
			error = std::string(description) + " expected vtable/function RVA is outside the image";
			return false;
		}
		std::uintptr_t actual = 0;
		if (!SafeRead(base + static_cast<std::uintptr_t>(entryOffset), actual))
		{
			std::ostringstream message;
			message << description << " vtable slot " << slot << " is unreadable";
			error = message.str();
			return false;
		}
		const void *actualEntry = reinterpret_cast<const void *>(actual);
		const void *expectedEntry = reinterpret_cast<const void *>(base + functionRva);
		if (actual != base + functionRva &&
			!Scrub001_IsKnownTf2ClientHook(static_cast<unsigned>(slot), actualEntry, expectedEntry))
		{
			std::ostringstream message;
			message << description << " vtable slot " << slot << " does not match the verified TF2 function";
			error = message.str();
			return false;
		}
		return true;
	}

	bool ValidateClientFunctionBytes(HMODULE client, std::uint32_t rva,
		const std::uint8_t *expected, std::size_t length, std::string &error);

	// The checkpoint writes engine/client object memory using build-specific
	// offsets and calls a specific INetChannel vtable slot. Fail closed unless
	// both supplied binaries and the critical engine vtable entries match the
	// exact Dec-23 engine / Dec-17 client pair inspected for this prototype.
	bool ValidateScrub001TargetBuild(std::string &error)
	{
#ifndef _WIN64
		error = "SCRUB-001 checkpoint restore is disabled on x86; only the inspected x64 TF2 binaries are supported";
		return false;
#else
		HMODULE engine = GetModuleHandleA("engine.dll");
		HMODULE client = GetModuleHandleA("client.dll");
		PeBuildFingerprint engineFingerprint{}, clientFingerprint{};
		if (!ReadPeBuildFingerprint(engine, engineFingerprint, error))
			{ error = "engine.dll build check failed: " + error; return false; }
		if (!ReadPeBuildFingerprint(client, clientFingerprint, error))
			{ error = "client.dll build check failed: " + error; return false; }

		constexpr PeBuildFingerprint kExpectedEngine{ 0x6b2b582d, 0x00802000 };
		constexpr PeBuildFingerprint kExpectedClient{ 0x6b243606, 0x0130e000 };
		if (engineFingerprint.timeDateStamp != kExpectedEngine.timeDateStamp ||
			engineFingerprint.sizeOfImage != kExpectedEngine.sizeOfImage)
		{
			std::ostringstream message;
			message << "engine.dll build is not the verified target (timestamp=0x" << std::hex
				<< engineFingerprint.timeDateStamp << ", imageSize=0x" << engineFingerprint.sizeOfImage << ")";
			error = message.str();
			return false;
		}
		if (clientFingerprint.timeDateStamp != kExpectedClient.timeDateStamp ||
			clientFingerprint.sizeOfImage != kExpectedClient.sizeOfImage)
		{
			std::ostringstream message;
			message << "client.dll build is not the verified target (timestamp=0x" << std::hex
				<< clientFingerprint.timeDateStamp << ", imageSize=0x" << clientFingerprint.sizeOfImage << ")";
			error = message.str();
			return false;
		}

		// Dec-23 engine.dll: CNetChan vtable and target slots.
		if (!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b1668, 16, 0x001d2e30,
			"CNetChan::GetSequenceNr", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b1668, 51, 0x001d7150,
			"CNetChan::SetSequenceData", error))
			return false;

		// Dec-23 engine.dll: CDemoPlayer cursor accessors and packet reader.
		if (!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x00369838, 1, 0x00073f50,
			"CDemoPlayer::GetDemoFile", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x00369838, 2, 0x00073f60,
			"CDemoPlayer::GetPlaybackStartTick", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x00369838, 3, 0x00073f70,
			"CDemoPlayer::GetPlaybackTick", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x00369838, 19, 0x00074f30,
			"CDemoPlayer::ReadPacket", error))
			return false;

		// Dec-17 client.dll: VClientEntityList003 is the IClientEntityList
		// secondary-base vtable, and C_BaseEntity's IClientNetworkable
		// subobject has the expected Pre/PostDataUpdate slots.
		if (!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 0, 0x0023df10,
			"IClientEntityList::GetClientNetworkable", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 1, 0x0023df30,
			"IClientEntityList::GetClientNetworkableFromHandle", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 2, 0x0023dfe0,
			"IClientEntityList::GetClientUnknownFromHandle", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 3, 0x0023deb0,
			"IClientEntityList::GetClientEntity", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 4, 0x0023dee0,
			"IClientEntityList::GetClientEntityFromHandle", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 5, 0x0023e150,
			"IClientEntityList::NumberOfEntities", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 6, 0x0023e020,
			"IClientEntityList::GetHighestEntityIndex", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 7, 0x001a1f70,
			"IClientEntityList::SetMaxEntities", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b3a4c8, 8, 0x001a1910,
			"IClientEntityList::GetMaxEntities", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b0ef00, 2, 0x001e2860,
			"IClientNetworkable::GetClientClass", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b0ef00, 6, 0x001e6ab0,
			"IClientNetworkable::PreDataUpdate", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b0ef00, 7, 0x001e60d0,
			"IClientNetworkable::PostDataUpdate", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b0ef00, 11, 0x001e2970,
			"IClientNetworkable::GetDataTableBasePtr", error))
			return false;

		// Dec-17 client.dll: CHLClient primary vtable and global-time wiring.
		if (!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b38f50, 0, 0x002338a0,
			"CHLClient::Init", error) ||
			!ValidateVtableEntry(client, clientFingerprint.sizeOfImage, 0x00b38f50, 35, 0x00233010,
			"CHLClient::FrameStageNotify", error))
			return false;

		// CHLClient::Init stores the engine-supplied CGlobalVarsBase* (R9) at client RVA 0x00FCDB58.
		static constexpr std::uint8_t kStoreGlobalVarsPointer[] = {
			0x48, 0x89, 0x1D, 0x2F, 0xA2, 0xD9, 0x00
		};
		if (!ValidateClientFunctionBytes(client, 0x00233922,
			kStoreGlobalVarsPointer, sizeof(kStoreGlobalVarsPointer), error))
			return false;

		// FRAME_NET_UPDATE_START calls engine GetLastTimeStamp and stores the
		// returned float at client RVA 0x010E71C8 (g_flLastPacketTimestamp).
		static constexpr std::uint8_t kStoreLastPacketTimestamp[] = {
			0xF3, 0x0F, 0x11, 0x05, 0x92, 0x40, 0xEB, 0x00
		};
		if (!ValidateClientFunctionBytes(client, 0x0023312E,
			kStoreLastPacketTimestamp, sizeof(kStoreLastPacketTimestamp), error))
			return false;

		// C_BaseEntity::PostDataUpdate loads gpGlobals and reads tickcount at +0x18.
		// A second client path loads gpGlobals from the same pointer slot and
		// reads interpolation_amount at +0x20.
		static constexpr std::uint8_t kLoadGlobalVarsForInterpolation[] = {
			0x48, 0x8B, 0x05, 0x77, 0xB8, 0xE6, 0x00
		};
		if (!ValidateClientFunctionBytes(client, 0x001622DA,
			kLoadGlobalVarsForInterpolation, sizeof(kLoadGlobalVarsForInterpolation), error))
			return false;
		static constexpr std::uint8_t kGlobalInterpolationAmountRead[] = {
			0xF3, 0x0F, 0x10, 0x70, 0x20
		};
		if (!ValidateClientFunctionBytes(client, 0x00162301,
			kGlobalInterpolationAmountRead, sizeof(kGlobalInterpolationAmountRead), error))
			return false;

		// Client entity timing code also reads curtime at gpGlobals + 0x0C.
		static constexpr std::uint8_t kGlobalCurtimeRead[] = { 0x8B, 0x50, 0x0C };
		if (!ValidateClientFunctionBytes(client, 0x00180A29,
			kGlobalCurtimeRead, sizeof(kGlobalCurtimeRead), error))
			return false;

		// C_BaseEntity::PostDataUpdate loads gpGlobals and reads tickcount at +0x18.
		static constexpr std::uint8_t kPostDataUpdateGlobalTickcountRead[] = {
			0x48, 0x8B, 0x05, 0x8D, 0x75, 0xDE, 0x00, 0x8B,
			0x48, 0x18
		};
		if (!ValidateClientFunctionBytes(client, 0x001E65C4,
			kPostDataUpdateGlobalTickcountRead, sizeof(kPostDataUpdateGlobalTickcountRead), error))
			return false;

		// Dec-23 engine.dll: public network-string-table interfaces.
		if (!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 1, 0x001ea440,
			"INetworkStringTableContainer::CreateStringTable", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 2, 0x001ec6b0,
			"INetworkStringTableContainer::RemoveAllTables", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 3, 0x001eae00,
			"INetworkStringTableContainer::FindTable", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 4, 0x001eaf50,
			"INetworkStringTableContainer::GetTable", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 5, 0x001eaea0,
			"INetworkStringTableContainer::GetNumTables", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 6, 0x001ea460,
			"INetworkStringTableContainer::CreateStringTableEx", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5290, 7, 0x001eca70,
			"INetworkStringTableContainer::SetAllowClientSideAddString", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 1, 0x00018680,
			"INetworkStringTable::GetTableName", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 2, 0x00017b10,
			"INetworkStringTable::GetTableId", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 3, 0x001eae90,
			"INetworkStringTable::GetNumStrings", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 4, 0x00055b70,
			"INetworkStringTable::GetMaxStrings", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 5, 0x00165530,
			"INetworkStringTable::GetEntryBits", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 6, 0x001ecc80,
			"INetworkStringTable::SetTick", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 7, 0x001ea390,
			"INetworkStringTable::ChangedSinceTick", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 8, 0x001e9fa0,
			"INetworkStringTable::AddString", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 9, 0x001eaeb0,
			"INetworkStringTable::GetString", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 10, 0x001ecbd0,
			"INetworkStringTable::SetStringUserData", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 11, 0x001eaf10,
			"INetworkStringTable::GetStringUserData", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 12, 0x001eadb0,
			"INetworkStringTable::FindStringIndex", error) ||
			!ValidateVtableEntry(engine, engineFingerprint.sizeOfImage, 0x003b5208, 13, 0x001ecbc0,
			"INetworkStringTable::SetStringChangedCallback", error))
			return false;

		return true;
#endif
	}

	struct DataChangedQueueDiagnostic
	{
		std::uintptr_t address = 0;
		std::uint16_t head = 0xFFFFu;
		std::uint16_t tail = 0xFFFFu;
		std::uint16_t count = 0;
	};

	bool ReadDataChangedQueueDiagnostic(DataChangedQueueDiagnostic &result, std::string &error)
	{
		result = DataChangedQueueDiagnostic{};
		HMODULE client = GetModuleHandleA("client.dll");
		if (!client) { error = "client.dll is not loaded"; return false; }
		result.address = reinterpret_cast<std::uintptr_t>(client) + 0x00FCDFA8;
		if (!SafeRead(result.address + 0x10, result.head) ||
			!SafeRead(result.address + 0x12, result.tail) ||
			!SafeRead(result.address + 0x16, result.count))
		{
			error = "client data-change event queue metadata is unreadable";
			return false;
		}
		return true;
	}

	// The pinned client.dll's global CUtlLinkedList<CDataChangedEvent,
	// unsigned short> starts at RVA 0x00FCDFA8. Source's CUtlLinkedList layout
	// and AddDataChangeEvent disassembly place head/tail/count at +0x10/+0x12/+0x16.
	// PreDataUpdate appends events here; ProcessOnDataChangedEvents drains them at
	// client render-start. Keep this queue empty at capture and restore boundaries.
	bool ValidateDataChangedQueueEmpty(std::string &error)
	{
		HMODULE client = GetModuleHandleA("client.dll");
		if (!client)
		{
			error = "client.dll is not loaded while checking the data-change event queue";
			return false;
		}
		const std::uintptr_t queue = reinterpret_cast<std::uintptr_t>(client) + 0x00FCDFA8;
		std::uint16_t head = 0;
		std::uint16_t tail = 0;
		std::uint16_t count = 0;
		if (!SafeRead(queue + 0x10, head) ||
			!SafeRead(queue + 0x12, tail) ||
			!SafeRead(queue + 0x16, count))
		{
			error = "client data-change event queue metadata is unreadable";
			return false;
		}
		if (count != 0 || head != 0xFFFFu || tail != 0xFFFFu)
		{
			std::ostringstream message;
			message << "client data-change event queue is not empty (count=" << count
				<< ", head=0x" << std::hex << head << ", tail=0x" << tail << ")";
			error = message.str();
			return false;
		}
		return true;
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
			void *instance = createInterface("VClientEntityList003", nullptr);
			void *interfaceVtable = nullptr;
			const std::uintptr_t expectedVtable =
				reinterpret_cast<std::uintptr_t>(client) + 0x00b3a4c8;
			if (!instance || !SafeRead(reinterpret_cast<std::uintptr_t>(instance), interfaceVtable) ||
				reinterpret_cast<std::uintptr_t>(interfaceVtable) != expectedVtable ||
				!IsReadableMemory(interfaceVtable, 9 * sizeof(void *)))
			{
				m_EntityList = nullptr;
				return;
			}
			m_EntityList = reinterpret_cast<IClientEntityListProbe *>(instance);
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
		bool indexedLeafArray = false;
		int type = -1;
		RecvVarProxyFn proxyFunction = nullptr;
		std::size_t storageSize = 0;
		std::vector<std::uint8_t> value;
	};

	bool ValidateHandleInterface(void *unknown, std::string &error)
	{
		if (!unknown || !IsReadableMemory(unknown, sizeof(void *)))
		{
			error = "IClientUnknown/IHandleEntity subobject is null or unreadable";
			return false;
		}
		void *vtable = nullptr;
		if (!SafeRead(reinterpret_cast<std::uintptr_t>(unknown), vtable) ||
			!vtable || !IsReadableMemory(vtable, 3 * sizeof(void *)))
		{
			error = "IHandleEntity vtable is unreadable";
			return false;
		}
		void *getHandleFunction = nullptr;
		if (!SafeRead(reinterpret_cast<std::uintptr_t>(vtable) + 2 * sizeof(void *), getHandleFunction))
		{
			error = "IHandleEntity::GetRefEHandle slot is unreadable";
			return false;
		}
		const std::uintptr_t clientBase =
			reinterpret_cast<std::uintptr_t>(GetModuleHandleA("client.dll"));
		const std::uintptr_t functionAddress = reinterpret_cast<std::uintptr_t>(getHandleFunction);
		// Uploaded Dec-17 client.dll .text section: RVA 0x1000, VirtualSize 0xA9BBEC.
		if (!clientBase || functionAddress < clientBase + 0x1000 ||
			functionAddress >= clientBase + 0x00A9CBEC)
		{
			error = "IHandleEntity::GetRefEHandle does not point into the verified client code section";
			return false;
		}
		return true;
	}

	struct CheckpointUnsupportedProperty
	{
		std::string path;
		int type = -1;
		int offset = -1;
		int elementIndex = -1;
		std::uintptr_t proxyFunction = 0;
		std::string reason;
	};

	struct CheckpointEntity
	{
		int entityIndex = -1;
		int classId = -1;
		std::uintptr_t handle = 0;
		std::uintptr_t networkableAddress = 0;
		std::uintptr_t dataBaseAddress = 0;
		bool dormant = false;
		std::string className;
		const ClientClassProbe *clientClass = nullptr;
		RecvTable *recvTable = nullptr;
		std::vector<CheckpointProperty> properties;
		std::vector<CheckpointUnsupportedProperty> unsupportedDetails;
		std::uint64_t fingerprint = 14695981039346656037ull;
		int unsupportedProperties = 0;
	};

	static std::string CheckpointRecvPropertyPath(const std::vector<const RecvProp *> &tablePath,
		const RecvProp *prop, int elementIndex)
	{
		std::string result;
		auto appendName = [&result](const char *name)
		{
			std::string value;
			if (!ReadSmallCString(name, value, 128) || value.empty()) value = "<unnamed>";
			if (!result.empty()) result += ".";
			result += value;
		};
		for (const RecvProp *tableProp : tablePath)
			if (tableProp) appendName(tableProp->m_pVarName);
		if (prop) appendName(prop->m_pVarName);
		if (elementIndex >= 0) result += "[" + std::to_string(elementIndex) + "]";
		return result.empty() ? "<unknown>" : result;
	}

	static void RecordUnsupportedProperty(CheckpointEntity &entity, const RecvProp *prop,
		const std::vector<const RecvProp *> &tablePath, int offset, int elementIndex,
		const char *reason, std::uintptr_t proxyFunction = 0)
	{
		++entity.unsupportedProperties;
		if (entity.unsupportedDetails.size() >= 65536) return;
		CheckpointUnsupportedProperty detail;
		detail.path = CheckpointRecvPropertyPath(tablePath, prop, elementIndex);
		detail.type = prop ? static_cast<int>(prop->GetType()) : -1;
		detail.offset = offset;
		detail.elementIndex = elementIndex;
		detail.proxyFunction = proxyFunction;
		detail.reason = reason ? reason : "unsupported receive property";
		entity.unsupportedDetails.push_back(std::move(detail));
	};


	static bool SetBufferReadPosition(CUtlBuffer *buffer, int position, int expectedMaxPut)
	{
		if (!buffer || !buffer->m_Memory.m_pMemory ||
			buffer->m_Memory.m_nAllocationCount <= 0 ||
			buffer->m_Memory.m_nAllocationCount > 16 * 1024 * 1024 ||
			buffer->m_nOffset < 0 ||
			buffer->m_nOffset > (std::numeric_limits<int>::max)() - buffer->m_Memory.m_nAllocationCount ||
			position < 0 || position >= expectedMaxPut || buffer->m_nMaxPut != expectedMaxPut)
			return false;

		const std::uintptr_t memoryAddress = reinterpret_cast<std::uintptr_t>(buffer->m_Memory.m_pMemory);
		const int allocationCount = buffer->m_Memory.m_nAllocationCount;
		const int previousGet = buffer->m_Get;
		const int previousPut = buffer->m_Put;
		const int previousOffset = buffer->m_nOffset;
		const std::uint8_t previousError = buffer->m_Error;
		const int previousWindowEnd = previousOffset + allocationCount;

		if (!IsReadableMemory(buffer->m_Memory.m_pMemory, static_cast<std::size_t>(allocationCount)))
			return false;

		buffer->m_Get = position;
		if (position > buffer->m_nMaxPut)
		{
			buffer->m_Error |= kGetOverflow;
			buffer->m_Get = previousGet;
			return false;
		}

		buffer->m_Error &= static_cast<std::uint8_t>(~kGetOverflow);
		if (position < buffer->m_nOffset || position >= previousWindowEnd)
		{
			if (!HasExecutableGetOverflowCallback(buffer))
			{
				buffer->m_Get = previousGet;
				buffer->m_Error = previousError;
				return false;
			}

			// StreamGetOverflow(-1) seeks the underlying file handle as well as
			// replacing the cached memory window. If the requested refill fails,
			// re-seek the previous logical cursor through the same engine callback.
			// If that rollback cannot be verified, leave GET_OVERFLOW set so normal
			// playback cannot continue using a buffer whose file-handle position is
			// no longer known to match its cached window.
			const bool refilled = buffer->InvokeGetOverflow(-1);
			const bool windowValid =
				buffer->m_Get == position &&
				buffer->m_Memory.m_pMemory == reinterpret_cast<void *>(memoryAddress) &&
				buffer->m_Memory.m_nAllocationCount == allocationCount &&
				buffer->m_nMaxPut == expectedMaxPut &&
				buffer->m_nOffset >= 0 &&
				buffer->m_nOffset <= (std::numeric_limits<int>::max)() - allocationCount &&
				position >= buffer->m_nOffset &&
				position < buffer->m_nOffset + allocationCount &&
				position < buffer->m_nMaxPut &&
				IsReadableMemory(buffer->m_Memory.m_pMemory, static_cast<std::size_t>(allocationCount));

			if (!refilled || !windowValid)
			{
				const bool canAttemptRollback = !refilled &&
					buffer->m_Memory.m_pMemory == reinterpret_cast<void *>(memoryAddress) &&
					buffer->m_Memory.m_nAllocationCount == allocationCount &&
					buffer->m_nMaxPut == expectedMaxPut &&
					IsReadableMemory(buffer->m_Memory.m_pMemory, static_cast<std::size_t>(allocationCount));
				if (canAttemptRollback)
				{
					buffer->m_Get = previousGet;
					buffer->m_Error &= static_cast<std::uint8_t>(~kGetOverflow);
					const bool rollbackRead = buffer->InvokeGetOverflow(-1);
					const bool rollbackValid = rollbackRead &&
						buffer->m_Get == previousGet &&
						buffer->m_Memory.m_pMemory == reinterpret_cast<void *>(memoryAddress) &&
						buffer->m_Memory.m_nAllocationCount == allocationCount &&
						buffer->m_nMaxPut == expectedMaxPut &&
						buffer->m_nOffset >= 0 &&
						buffer->m_nOffset <= (std::numeric_limits<int>::max)() - allocationCount &&
						previousGet >= buffer->m_nOffset &&
						previousGet < buffer->m_nOffset + allocationCount &&
						previousGet < buffer->m_nMaxPut &&
						IsReadableMemory(buffer->m_Memory.m_pMemory, static_cast<std::size_t>(allocationCount));
					if (rollbackValid)
					{
						buffer->m_Put = previousPut;
						buffer->m_Error = previousError;
						return false;
					}
				}

				buffer->m_Error |= kGetOverflow;
				return false;
			}
		}

		return buffer->m_Get == position &&
			position >= buffer->m_nOffset &&
			buffer->m_nOffset <= (std::numeric_limits<int>::max)() - allocationCount &&
			position < buffer->m_nOffset + allocationCount &&
			position < buffer->m_nMaxPut &&
			(buffer->m_Error & kGetOverflow) == 0;
	}

	using DemoFileProbeLayout = DemoFile;
	using DemoPlayerPrefixProbeLayout = DemoPlayerPrefix;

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
		bool streamBuffer = false;
		int readPosition = -1;
		int bufferLength = -1;
		std::uintptr_t bufferDataAddress = 0;
		int bufferAllocationCount = 0;
		int bufferGrowSize = 0;
		int bufferPut = -1;
		std::uint8_t bufferError = 0;
		std::uint8_t bufferFlags = 0;
		std::uint8_t bufferReserved = 0;
		int bufferTab = 0;
		int bufferOffset = 0;
		int playbackTick = -1;
		int previousTick = -1;
		int skipToTick = -1;
		int endTick = 0;
		unsigned int skipPacketsPlayed = 0;
		float autoResumeTime = 0.0f;
		float playbackRateModifier = 1.0f;
		bool interpolateView = false;
		bool resetInterpolation = false;
		Scrub001EngineAbi::DemoCmdInfo lastCmdInfo{};
		std::vector<DemoCommandQueue> destinationCommands;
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
			if (!file)
			{
				error = "active CDemoPlayer has no CDemoFile";
				return false;
			}
			if (!IsReadableMemory(file, sizeof(DemoFileProbeLayout)))
			{
				error = "active CDemoFile object is unreadable";
				return false;
			}
			if (!file->buffer)
			{
				error = "active CDemoFile has a null CUtlBuffer pointer";
				return false;
			}
			if (!IsReadableMemory(file->buffer, sizeof(CUtlBuffer)))
			{
				std::ostringstream message;
				message << "active demo CUtlBuffer object is unreadable (file=0x" << std::hex
					<< reinterpret_cast<std::uintptr_t>(file) << ", buffer=0x"
					<< reinterpret_cast<std::uintptr_t>(file->buffer) << ", "
					<< DescribeMemoryRegion(file->buffer) << ")";
				error = message.str();
				return false;
			}

			const Scrub001EngineAbi::CUtlBuffer &buffer = *file->buffer;
			const bool streamBuffer = file->isStreamBuffer;
			const int readPosition = buffer.TellGet();
			const int bufferLength = buffer.TellMaxPut();
			const int allocationCount = buffer.m_Memory.m_nAllocationCount;
			if (readPosition < 0 || bufferLength <= 0 || readPosition >= bufferLength ||
				!buffer.m_Memory.m_pMemory || allocationCount <= 0 || allocationCount > 16 * 1024 * 1024 ||
				buffer.m_Memory.m_nGrowSize < 0 || buffer.m_nOffset < 0 ||
				buffer.m_nOffset > (std::numeric_limits<int>::max)() - allocationCount ||
				readPosition < buffer.m_nOffset ||
				readPosition >= buffer.m_nOffset + allocationCount ||
				(!streamBuffer && (bufferLength > buffer.m_nOffset + allocationCount ||
					buffer.m_Put < buffer.m_nOffset)) ||
				buffer.m_Error != 0 ||
				!IsReadableMemory(buffer.m_Memory.m_pMemory, static_cast<std::size_t>(allocationCount)) ||
				(streamBuffer && !HasExecutableGetOverflowCallback(file->buffer)))
			{
				std::string fileName;
				ReadSmallCString(file->fileName, fileName, kMaxOsPath);
				std::ostringstream message;
				message << "demo buffer cursor/allocation metadata is outside the supported range"
					<< " (stream=" << (streamBuffer ? "true" : "false")
					<< ", file=" << fileName
					<< ", get=" << readPosition << ", max_put=" << bufferLength
					<< ", offset=" << buffer.m_nOffset << ", allocation=" << allocationCount
					<< ", callback=" << (HasExecutableGetOverflowCallback(file->buffer) ? "executable" : "unavailable")
					<< ")";
				error = message.str();
				return false;
			}

			checkpoint.valid = true;
			checkpoint.playerAddress = m_PlayerAddress;
			checkpoint.fileAddress = reinterpret_cast<std::uintptr_t>(file);
			checkpoint.bufferAddress = reinterpret_cast<std::uintptr_t>(file->buffer);
			checkpoint.streamBuffer = streamBuffer;
			checkpoint.readPosition = readPosition;
			checkpoint.bufferLength = bufferLength;
			checkpoint.bufferDataAddress = reinterpret_cast<std::uintptr_t>(buffer.m_Memory.m_pMemory);
			checkpoint.bufferAllocationCount = buffer.m_Memory.m_nAllocationCount;
			checkpoint.bufferGrowSize = buffer.m_Memory.m_nGrowSize;
			checkpoint.bufferPut = buffer.m_Put;
			checkpoint.bufferError = buffer.m_Error;
			checkpoint.bufferFlags = buffer.m_Flags;
			checkpoint.bufferReserved = buffer.m_Reserved;
			checkpoint.bufferTab = buffer.m_nTab;
			checkpoint.bufferOffset = buffer.m_nOffset;
			checkpoint.playbackTick = player->GetPlaybackTick();
			checkpoint.fileName.clear();
			if (!ReadSmallCString(file->fileName, checkpoint.fileName, kMaxOsPath))
			{
				error = "could not read the active demo filename";
				return false;
			}
			auto *state = reinterpret_cast<DemoPlayerPrefixProbeLayout *>(m_PlayerAddress);
			if (!SafeRead(m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, previousTick), checkpoint.previousTick))
			{
				error = "could not read the demo player's previous interpolation tick";
				return false;
			}

			const auto &queue = state->destCmdInfo;
			if (queue.m_Size < 0 || queue.m_Size > 4096 ||
				queue.m_nAllocationCount < queue.m_Size || queue.m_nAllocationCount > 8192 ||
				(queue.m_Size > 0 && (!queue.m_pElements || queue.m_pElements != queue.m_pMemory)))
			{
				error = "demo view-command interpolation queue has an invalid vector layout";
				return false;
			}
			if (queue.m_Size > 0)
			{
				const std::size_t bytes = static_cast<std::size_t>(queue.m_Size) * sizeof(DemoCommandQueue);
				if (!IsReadableMemory(queue.m_pElements, bytes))
				{
					error = "demo view-command interpolation queue data is unreadable";
					return false;
				}
				checkpoint.destinationCommands.resize(static_cast<std::size_t>(queue.m_Size));
				std::memcpy(checkpoint.destinationCommands.data(), queue.m_pElements, bytes);
			}

			checkpoint.skipToTick = state->skipToTick;
			checkpoint.endTick = state->endTick;
			checkpoint.skipPacketsPlayed = state->skipPacketsPlayed;
			checkpoint.autoResumeTime = state->autoResumeTime;
			checkpoint.playbackRateModifier = state->playbackRateModifier;
			checkpoint.interpolateView = state->interpolateView;
			checkpoint.resetInterpolation = state->resetInterpolation;
			std::memcpy(&checkpoint.lastCmdInfo, &state->lastCmdInfo, sizeof(checkpoint.lastCmdInfo));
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
				!IsReadableMemory(file->buffer, sizeof(CUtlBuffer)) ||
				file->isStreamBuffer != checkpoint.streamBuffer)
			{
				error = "demo file or buffer identity/type changed since checkpoint capture";
				return false;
			}
			std::string currentName;
			const Scrub001EngineAbi::CUtlBuffer &buffer = *file->buffer;
			const int currentAllocation = buffer.m_Memory.m_nAllocationCount;
			const bool streamWindowValid = checkpoint.streamBuffer &&
				buffer.m_nOffset >= 0 && currentAllocation > 0 &&
				buffer.m_nOffset <= (std::numeric_limits<int>::max)() - currentAllocation &&
				buffer.m_Get >= buffer.m_nOffset &&
				buffer.m_Get < buffer.m_nOffset + currentAllocation;
			const bool memoryWindowValid = !checkpoint.streamBuffer &&
				buffer.m_nOffset == checkpoint.bufferOffset &&
				buffer.m_nOffset >= 0 && currentAllocation > 0 &&
				buffer.m_nOffset <= (std::numeric_limits<int>::max)() - currentAllocation &&
				buffer.m_Get >= buffer.m_nOffset &&
				buffer.m_Get < buffer.m_nOffset + currentAllocation;
			if (!ReadSmallCString(file->fileName, currentName, kMaxOsPath) ||
				currentName != checkpoint.fileName ||
				buffer.TellMaxPut() != checkpoint.bufferLength ||
				checkpoint.readPosition < 0 || checkpoint.readPosition >= checkpoint.bufferLength ||
				reinterpret_cast<std::uintptr_t>(buffer.m_Memory.m_pMemory) != checkpoint.bufferDataAddress ||
				currentAllocation != checkpoint.bufferAllocationCount ||
				buffer.m_Memory.m_nGrowSize != checkpoint.bufferGrowSize ||
				buffer.m_Put != checkpoint.bufferPut ||
				buffer.m_Flags != checkpoint.bufferFlags ||
				buffer.m_Reserved != checkpoint.bufferReserved ||
				buffer.m_nTab != checkpoint.bufferTab ||
				(!streamWindowValid && !memoryWindowValid) ||
				buffer.m_Error != 0 ||
				!IsReadableMemory(buffer.m_Memory.m_pMemory,
					static_cast<std::size_t>(checkpoint.bufferAllocationCount)) ||
				(checkpoint.streamBuffer && !HasExecutableGetOverflowCallback(file->buffer)))
			{
				error = "demo buffer allocation, metadata, file identity or error state changed since checkpoint capture";
				return false;
			}
			const std::uintptr_t startTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, startTick);
			const std::uintptr_t previousTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, previousTick);
			auto *state = reinterpret_cast<DemoPlayerPrefixProbeLayout *>(m_PlayerAddress);
			if (!IsReadableMemory(state, sizeof(DemoPlayerPrefixProbeLayout)))
			{
				error = "demo player layout is not readable through interpolation state";
				return false;
			}
			const auto &queue = state->destCmdInfo;
			const std::size_t savedCount = checkpoint.destinationCommands.size();
			if (!IsWritableMemory(reinterpret_cast<const void *>(startTickAddress), sizeof(int)) ||
				!IsWritableMemory(reinterpret_cast<const void *>(previousTickAddress), sizeof(int)) ||
				!IsWritableMemory(file->buffer, sizeof(CUtlBuffer)) ||
				queue.m_Size < 0 || queue.m_Size > 4096 ||
				queue.m_nAllocationCount < queue.m_Size || queue.m_nAllocationCount > 8192 ||
				queue.m_nAllocationCount < static_cast<int>(savedCount) ||
				(savedCount > 0 && (!queue.m_pElements || queue.m_pElements != queue.m_pMemory ||
					!IsWritableMemory(queue.m_pElements, savedCount * sizeof(DemoCommandQueue)))) ||
				!IsWritableMemory(&state->destCmdInfo.m_Size, sizeof(state->destCmdInfo.m_Size)) ||
				!IsWritableMemory(&state->lastCmdInfo, sizeof(state->lastCmdInfo)) ||
				!IsWritableMemory(&state->interpolateView, sizeof(state->interpolateView)) ||
				!IsWritableMemory(&state->resetInterpolation, sizeof(state->resetInterpolation)) ||
				!IsWritableMemory(&state->skipToTick, sizeof(state->skipToTick)) ||
				!IsWritableMemory(&state->endTick, sizeof(state->endTick)) ||
				!IsWritableMemory(&state->skipPacketsPlayed, sizeof(state->skipPacketsPlayed)) ||
				!IsWritableMemory(&state->autoResumeTime, sizeof(state->autoResumeTime)) ||
				!IsWritableMemory(&state->playbackRateModifier, sizeof(state->playbackRateModifier)))
			{
				error = "demo player/cursor or interpolation-queue state is not writable/compatible";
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
			if (!SetBufferReadPosition(file->buffer, checkpoint.readPosition, checkpoint.bufferLength))
			{
				error = "failed to reposition the demo file reader";
				return false;
			}
			// Restore the original read-overflow flag after SetBufferReadPosition
			// clears it as part of safely repositioning the reader.
			file->buffer->m_Error = checkpoint.bufferError;
			const std::uintptr_t startTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, startTick);
			const std::uintptr_t previousTickAddress = m_PlayerAddress + offsetof(DemoPlayerPrefixProbeLayout, previousTick);
			auto *state = reinterpret_cast<DemoPlayerPrefixProbeLayout *>(m_PlayerAddress);
			std::memcpy(reinterpret_cast<void *>(startTickAddress), &newStartTick, sizeof(newStartTick));
			std::memcpy(reinterpret_cast<void *>(previousTickAddress), &checkpoint.previousTick, sizeof(checkpoint.previousTick));

			const int queueCount = static_cast<int>(checkpoint.destinationCommands.size());
			if (queueCount > 0)
				std::memcpy(state->destCmdInfo.m_pElements, checkpoint.destinationCommands.data(),
					static_cast<std::size_t>(queueCount) * sizeof(DemoCommandQueue));
			std::memcpy(&state->destCmdInfo.m_Size, &queueCount, sizeof(queueCount));
			std::memcpy(&state->lastCmdInfo, &checkpoint.lastCmdInfo, sizeof(checkpoint.lastCmdInfo));
			std::memcpy(&state->interpolateView, &checkpoint.interpolateView, sizeof(checkpoint.interpolateView));
			std::memcpy(&state->resetInterpolation, &checkpoint.resetInterpolation, sizeof(checkpoint.resetInterpolation));
			std::memcpy(&state->skipToTick, &checkpoint.skipToTick, sizeof(checkpoint.skipToTick));
			std::memcpy(&state->endTick, &checkpoint.endTick, sizeof(checkpoint.endTick));
			std::memcpy(&state->skipPacketsPlayed, &checkpoint.skipPacketsPlayed, sizeof(checkpoint.skipPacketsPlayed));
			std::memcpy(&state->autoResumeTime, &checkpoint.autoResumeTime, sizeof(checkpoint.autoResumeTime));
			std::memcpy(&state->playbackRateModifier, &checkpoint.playbackRateModifier, sizeof(checkpoint.playbackRateModifier));
			return true;
		}

	private:
		HMODULE m_Engine = nullptr;
		std::uintptr_t m_PlayerVtable = 0;
		std::uintptr_t m_PlayerAddress = 0;
		bool m_Ready = false;
	};

	std::uint64_t HashCheckpointBytes(std::uint64_t hash, const void *data, std::size_t size)
	{
		const auto *bytes = static_cast<const std::uint8_t *>(data);
		for (std::size_t i = 0; i < size; ++i)
		{
			hash ^= bytes[i];
			hash *= 1099511628211ull;
		}
		return hash;
	}

	static std::string CheckpointPointerString(std::uintptr_t value)
	{
		std::ostringstream stream;
		stream << "0x" << std::hex << value;
		return stream.str();
	}

	static std::string CheckpointBytesHex(const void *data, std::size_t size)
	{
		static const char digits[] = "0123456789abcdef";
		const auto *bytes = static_cast<const std::uint8_t *>(data);
		std::string result;
		result.reserve(size * 2);
		for (std::size_t i = 0; i < size; ++i)
		{
			result.push_back(digits[(bytes[i] >> 4) & 0x0f]);
			result.push_back(digits[bytes[i] & 0x0f]);
		}
		return result;
	}

	struct CheckpointFrameDiagnostic
	{
		int index = -1;
		std::uintptr_t address = 0;
		std::uintptr_t vtable = 0;
		int tick = -1;
		int lastEntity = -1;
		std::uintptr_t fromBaseline = 0;
		std::uintptr_t transmitAlways = 0;
		std::uintptr_t next = 0;
		std::uintptr_t snapshot = 0;
		std::uint64_t transmitHash = 0;
		std::vector<std::uint8_t> transmitBits;
		int transmitBitCount = 0;
		bool transmitBitsReadable = false;
		bool writable = false;
	};

	struct CheckpointFrameManagerDiagnostic
	{
		bool headerReadable = false;
		bool listConsistent = false;
		bool managerWritable = false;
		std::uintptr_t manager = 0;
		std::uintptr_t vtable = 0;
		std::uintptr_t head = 0;
		std::uintptr_t tail = 0;
		int count = -1;
		std::string error;
		std::vector<CheckpointFrameDiagnostic> frames;
	};

	static bool DiagnoseCheckpointFrameManager(std::uintptr_t manager,
		CheckpointFrameManagerDiagnostic &result)
	{
		result = CheckpointFrameManagerDiagnostic{};
		result.manager = manager;
		const std::size_t pointerSize = sizeof(void *);
		if (!manager || !IsReadableMemory(reinterpret_cast<const void *>(manager), 4 * pointerSize))
		{
			result.error = "frame-manager header is null or unreadable";
			return false;
		}
		if (!SafeRead(manager, result.vtable) ||
			!SafeRead(manager + pointerSize, result.head) ||
			!SafeRead(manager + 2 * pointerSize, result.tail) ||
			!SafeRead(manager + 3 * pointerSize, result.count))
		{
			result.error = "could not read all frame-manager header fields";
			return false;
		}
		result.headerReadable = true;
		result.managerWritable =
			IsWritableMemory(reinterpret_cast<const void *>(manager + pointerSize), 2 * pointerSize) &&
			IsWritableMemory(reinterpret_cast<const void *>(manager + 3 * pointerSize), sizeof(int));
		if (result.count < 0 || result.count > 512)
		{
			result.error = "frame-manager count is outside diagnostic bounds 0..512";
			return false;
		}
		if (result.count == 0)
		{
			result.listConsistent = !result.head && !result.tail;
			if (!result.listConsistent) result.error = "empty frame manager has non-null head/tail";
			return true;
		}
		if (!result.head || !result.tail)
		{
			result.error = "non-empty frame manager has a null head/tail";
			return false;
		}

		const std::size_t bitsOffset = pointerSize + 8;
		const std::size_t fromBaselineOffset = bitsOffset + 256;
		const std::size_t transmitAlwaysOffset = fromBaselineOffset + pointerSize;
		const std::size_t nextOffset = transmitAlwaysOffset + pointerSize;
		const std::size_t snapshotOffset = nextOffset + pointerSize;
		std::uintptr_t current = result.head;
		std::uintptr_t last = 0;
		std::uintptr_t firstVtable = 0;
		std::set<std::uintptr_t> visited;

		for (int i = 0; i < result.count; ++i)
		{
			if (!current)
			{
				result.error = "frame list ended before its declared count";
				break;
			}
			if (!visited.insert(current).second)
			{
				result.error = "frame list contains a cycle";
				break;
			}
			CheckpointFrameDiagnostic frame;
			frame.index = i;
			frame.address = current;
			if (!IsReadableMemory(reinterpret_cast<const void *>(current), snapshotOffset + pointerSize) ||
				!SafeRead(current, frame.vtable) ||
				!SafeRead(current + pointerSize, frame.lastEntity) ||
				!SafeRead(current + pointerSize + 4, frame.tick) ||
				!SafeRead(current + fromBaselineOffset, frame.fromBaseline) ||
				!SafeRead(current + transmitAlwaysOffset, frame.transmitAlways) ||
				!SafeRead(current + nextOffset, frame.next) ||
				!SafeRead(current + snapshotOffset, frame.snapshot))
			{
				result.error = "frame node or one of its metadata fields is unreadable";
				break;
			}
			if (i == 0) firstVtable = frame.vtable;
			if (frame.vtable != firstVtable && result.error.empty())
				result.error = "frame nodes do not share one vtable";
			if (IsReadableMemory(reinterpret_cast<const void *>(current + bitsOffset), 256))
			{
				frame.transmitBitsReadable = true;
				const auto *bits = reinterpret_cast<const std::uint8_t *>(current + bitsOffset);
				frame.transmitBits.assign(bits, bits + 256);
				frame.transmitHash = HashCheckpointBytes(14695981039346656037ull, bits, 256);
				for (std::size_t b = 0; b < 256; ++b)
				{
					unsigned value = bits[b];
					while (value) { value &= value - 1; ++frame.transmitBitCount; }
				}
			}
			const std::size_t nextWriteOffset = 256 + 8 + 3 * pointerSize;
			frame.writable =
				IsWritableMemory(reinterpret_cast<const void *>(current + pointerSize), 8) &&
				IsWritableMemory(reinterpret_cast<const void *>(current + bitsOffset), 256) &&
				IsWritableMemory(reinterpret_cast<const void *>(current + nextWriteOffset), pointerSize);
			result.frames.push_back(frame);
			last = current;
			current = frame.next;
		}
		result.listConsistent = result.frames.size() == static_cast<std::size_t>(result.count) &&
			last == result.tail && current == 0;
		if (!result.listConsistent && result.error.empty())
			result.error = "frame-node traversal disagrees with manager count/tail";
		return result.headerReadable;
	}

	struct StringTableFingerprint
	{
		std::uint64_t hash = 14695981039346656037ull;
		int tableCount = 0;
		std::size_t entryCount = 0;
		std::size_t userDataBytes = 0;
	};

	class StringTableProbe
	{
	public:
		bool Initialize(std::string &error)
		{
			if (m_Container) return true;
			HMODULE engine = GetModuleHandleA("engine.dll");
			if (!engine) { error = "engine.dll is not loaded for client string-table probe"; return false; }
			using CreateInterfaceFn = void *(__cdecl *)(const char *, int *);
			CreateInterfaceFn createInterface = reinterpret_cast<CreateInterfaceFn>(
				GetProcAddress(engine, "CreateInterface"));
			if (!createInterface) { error = "engine.dll does not export CreateInterface"; return false; }
			int returnCode = 0;
			void *instance = createInterface("VEngineClientStringTable001", &returnCode);
			if (!instance || returnCode != 0 || !IsReadableMemory(instance, sizeof(void *)))
			{
				error = "VEngineClientStringTable001 is unavailable";
				return false;
			}
			void *containerVtable = nullptr;
			const std::uintptr_t expectedContainerVtable =
				reinterpret_cast<std::uintptr_t>(engine) + 0x003b5290;
			if (!SafeRead(reinterpret_cast<std::uintptr_t>(instance), containerVtable) ||
				reinterpret_cast<std::uintptr_t>(containerVtable) != expectedContainerVtable ||
				!IsReadableMemory(containerVtable, 8 * sizeof(void *)))
			{
				error = "string-table interface does not use the verified CNetworkStringTableContainer vtable";
				return false;
			}
			m_Container = static_cast<INetworkStringTableContainerProbe *>(instance);
			m_EngineModule = engine;
			return true;
		}

		bool Ready() const { return m_Container != nullptr; }

		bool Capture(StringTableFingerprint &result, std::string &error) const
		{
			if (!m_Container || !IsReadableMemory(m_Container, sizeof(void *)))
			{
				error = "client string-table container is no longer readable";
				return false;
			}
			void *containerVtable = nullptr;
			if (!SafeRead(reinterpret_cast<std::uintptr_t>(m_Container), containerVtable) ||
				reinterpret_cast<std::uintptr_t>(containerVtable) !=
					reinterpret_cast<std::uintptr_t>(m_EngineModule) + 0x003b5290)
			{
				error = "client string-table container vtable changed since probe initialization";
				return false;
			}

			const int tableCount = m_Container->GetNumTables();
			if (tableCount < 0 || tableCount > 32)
			{
				error = "client string-table container reports an invalid table count";
				return false;
			}
			result = StringTableFingerprint{};
			result.tableCount = tableCount;
			result.hash = HashCheckpointBytes(result.hash, &tableCount, sizeof(tableCount));

			constexpr std::size_t kMaxTotalUserDataBytes = 64ull * 1024ull * 1024ull;
			constexpr int kMaxEntriesPerTable = 1 << 20;
			constexpr int kMaxStringLength = 4096;
			constexpr int kMaxUserDataLength = 1 << 20;
			std::set<int> seenIds;

			for (int slot = 0; slot < tableCount; ++slot)
			{
				INetworkStringTableProbe *table = m_Container->GetTable(slot);
				if (!table || !IsReadableMemory(table, sizeof(void *)))
				{
					error = "client string-table slot is null or unreadable";
					return false;
				}
				void *tableVtable = nullptr;
				if (!SafeRead(reinterpret_cast<std::uintptr_t>(table), tableVtable) ||
					reinterpret_cast<std::uintptr_t>(tableVtable) !=
						reinterpret_cast<std::uintptr_t>(m_EngineModule) + 0x003b5208 ||
					!IsReadableMemory(tableVtable, 14 * sizeof(void *)))
				{
					error = "client string-table instance does not use the verified CNetworkStringTable vtable";
					return false;
				}
				const int tableId = table->GetTableId();
				const int numStrings = table->GetNumStrings();
				const int maxStrings = table->GetMaxStrings();
				const int entryBits = table->GetEntryBits();
				if (tableId < 0 || tableId >= 32 || !seenIds.insert(tableId).second ||
					numStrings < 0 || numStrings > kMaxEntriesPerTable ||
					maxStrings < numStrings || maxStrings > kMaxEntriesPerTable ||
					entryBits < 0 || entryBits > 32)
				{
					error = "client string-table metadata is outside supported bounds";
					return false;
				}

				std::string tableName;
				if (!ReadSmallCString(table->GetTableName(), tableName, 256))
				{
					error = "could not safely read a client string-table name";
					return false;
				}

				result.hash = HashCheckpointBytes(result.hash, &tableId, sizeof(tableId));
				result.hash = HashCheckpointBytes(result.hash, &numStrings, sizeof(numStrings));
				result.hash = HashCheckpointBytes(result.hash, &maxStrings, sizeof(maxStrings));
				result.hash = HashCheckpointBytes(result.hash, &entryBits, sizeof(entryBits));
				const std::uint32_t nameLength = static_cast<std::uint32_t>(tableName.size());
				result.hash = HashCheckpointBytes(result.hash, &nameLength, sizeof(nameLength));
				result.hash = HashCheckpointBytes(result.hash, tableName.data(), tableName.size());

				for (int entry = 0; entry < numStrings; ++entry)
				{
					std::string value;
					if (!ReadSmallCString(table->GetString(entry), value, kMaxStringLength))
					{
						error = "could not safely read a client string-table entry";
						return false;
					}
					const std::uint32_t valueLength = static_cast<std::uint32_t>(value.size());
					result.hash = HashCheckpointBytes(result.hash, &valueLength, sizeof(valueLength));
					result.hash = HashCheckpointBytes(result.hash, value.data(), value.size());

					int userDataLength = 0;
					const void *userData = table->GetStringUserData(entry, &userDataLength);
					if (userDataLength < 0 || userDataLength > kMaxUserDataLength)
					{
						error = "client string-table entry has an unsupported user-data length";
						return false;
					}
					if (userDataLength > 0 &&
						(!userData || !IsReadableMemory(userData, static_cast<std::size_t>(userDataLength))))
					{
						error = "client string-table entry user-data is unreadable";
						return false;
					}
					if (result.userDataBytes > kMaxTotalUserDataBytes - static_cast<std::size_t>(userDataLength))
					{
						error = "client string-table user-data exceeds the total checkpoint fingerprint limit";
						return false;
					}
					result.userDataBytes += static_cast<std::size_t>(userDataLength);
					result.hash = HashCheckpointBytes(result.hash, &userDataLength, sizeof(userDataLength));
					if (userDataLength)
						result.hash = HashCheckpointBytes(result.hash, userData, static_cast<std::size_t>(userDataLength));
					++result.entryCount;
				}
			}
			return true;
		}

	private:
		HMODULE m_EngineModule = nullptr;
		INetworkStringTableContainerProbe *m_Container = nullptr;
	};

	struct ClientNetworkStateCheckpoint
	{
		std::uintptr_t clientStateAddress = 0;
		std::uintptr_t netChannelAddress = 0;
		int currentSequence = 0;
		int netOutSequence = 0;
		int netInSequence = 0;
		int netOutSequenceAck = 0;
		Scrub001EngineAbi::ClockDriftState clockDrift{};
		int deltaTick = -1;
		bool paused = false;
		float pausedExpireTime = 0.0f;
		int viewEntity = 0;
		int serverCount = 0;
		int signonState = 0;
		int maxClients = 0;
		int playerSlot = 0;
		std::uint64_t baselineFingerprint = 14695981039346656037ull;
		int baselineCount = 0;
		std::size_t baselineBytes = 0;
		std::uintptr_t serverClassArrayAddress = 0;
		std::uint64_t serverClassFingerprint = 14695981039346656037ull;
		int serverClassCount = 0;
		int serverClassBits = 0;
	};

	class ClientNetworkStateProbe
	{
	public:
		static bool Capture(std::uintptr_t address, ClientNetworkStateCheckpoint &result, std::string &error)
		{
			using namespace Scrub001EngineAbi;
			auto *state = reinterpret_cast<CBaseClientStatePrefix *>(address);
			if (!address || !IsReadableMemory(state, sizeof(CBaseClientStatePrefix)))
			{
				error = "client base-state prefix is not readable at the validated client address";
				return false;
			}

			for (int i = 0; i < 3; ++i)
			{
				if (!state->baseVtables[i] || !IsReadableMemory(state->baseVtables[i], sizeof(void *)))
				{
					error = "client base-state contains an invalid interface vtable";
					return false;
				}
			}

			if (!state->netChannel || !IsReadableMemory(state->netChannel, sizeof(void *)))
			{
				error = "client network channel is null or unreadable";
				return false;
			}
			void *channelVtable = nullptr;
			const std::uintptr_t channelAddress = reinterpret_cast<std::uintptr_t>(state->netChannel);
			const std::uintptr_t expectedChannelVtable =
				reinterpret_cast<std::uintptr_t>(GetModuleHandleA("engine.dll")) + 0x003b1668;
			if (!SafeRead(channelAddress, channelVtable) ||
				reinterpret_cast<std::uintptr_t>(channelVtable) != expectedChannelVtable ||
				!IsReadableMemory(channelVtable, 52 * sizeof(void *)))
			{
				error = "client network channel is not the verified Dec-23 TF2 CNetChan implementation";
				return false;
			}

			result = ClientNetworkStateCheckpoint{};
			result.clientStateAddress = address;
			result.netChannelAddress = reinterpret_cast<std::uintptr_t>(state->netChannel);
			// The actual TF2 engine binary's GetSequenceNr implementation reads
			// outgoing/incoming counters at +0x0C/+0x10; its SetSequenceData vtable
			// entry writes those plus the ack counter at +0x14. Capture these fields
			// directly rather than calling the non-virtual GetSequenceData helper.
			if (!SafeRead(channelAddress + 0x0C, result.netOutSequence) ||
				!SafeRead(channelAddress + 0x10, result.netInSequence) ||
				!SafeRead(channelAddress + 0x14, result.netOutSequenceAck))
			{
				error = "TF2 netchannel sequence fields are unreadable";
				return false;
			}
			result.currentSequence = state->currentSequence;
			std::memcpy(&result.clockDrift, &state->clockDrift, sizeof(result.clockDrift));
			result.deltaTick = state->deltaTick;
			result.paused = state->paused;
			result.pausedExpireTime = state->pausedExpireTime;
			result.viewEntity = state->viewEntity;
			result.serverCount = state->serverCount;
			result.signonState = state->signonState;
			result.maxClients = state->maxClients;
			result.playerSlot = state->playerSlot;

			if (!IsReadableMemory(state->entityBaselines, sizeof(state->entityBaselines)))
			{
				error = "client entity-baseline pointer tables are unreadable";
				return false;
			}

			for (int baseline = 0; baseline < 2; ++baseline)
			{
				for (int index = 0; index < 2048; ++index)
				{
					const std::uintptr_t slotAddress = reinterpret_cast<std::uintptr_t>(&state->entityBaselines[baseline][index]);
					PackedEntityProbeLayout *packed = nullptr;
					if (!SafeRead(slotAddress, packed))
					{
						std::ostringstream message;
						message << "client entity-baseline pointer slot is unreadable (table=" << baseline
							<< ", index=" << index << ", slot=0x" << std::hex << slotAddress
							<< ", " << DescribeMemoryRegion(reinterpret_cast<const void *>(slotAddress)) << ")";
						error = message.str();
						return false;
					}
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint, &baseline, sizeof(baseline));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint, &index, sizeof(index));
					const bool present = packed != nullptr;
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint, &present, sizeof(present));
					const std::uintptr_t packedAddress = reinterpret_cast<std::uintptr_t>(packed);
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint, &packedAddress, sizeof(packedAddress));
					if (!packed) continue;

					if (!IsReadableMemory(packed, sizeof(PackedEntityProbeLayout)))
					{
						std::ostringstream message;
						message << "a client PackedEntity baseline is unreadable (table=" << baseline
							<< ", index=" << index << ", slot=0x" << std::hex << slotAddress
							<< ", pointer=0x" << packedAddress
							<< ", required_bytes=0x" << sizeof(PackedEntityProbeLayout)
							<< ", alignment=" << std::dec << (packedAddress % alignof(PackedEntityProbeLayout))
							<< ", " << DescribeMemoryRegion(packed) << ")";
						error = message.str();
						return false;
					}
					const auto &recipients = packed->recipients;
					if (packed->entityIndex != index || packed->bits < 0 ||
						recipients.m_Size != 0 || recipients.m_nAllocationCount < 0 ||
						recipients.m_nAllocationCount > 65536 ||
						recipients.m_Size > recipients.m_nAllocationCount ||
						packed->changeFrameList != nullptr)
					{
						error = "a client baseline uses compressed data, recipients, changelist state, or an invalid layout";
						return false;
					}

					// Recipient lists must stay empty, but their allocation identity
					// and allocator metadata are part of the PackedEntity lifetime.
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&recipients.m_pMemory, sizeof(recipients.m_pMemory));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&recipients.m_nAllocationCount, sizeof(recipients.m_nAllocationCount));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&recipients.m_nGrowSize, sizeof(recipients.m_nGrowSize));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&recipients.m_Size, sizeof(recipients.m_Size));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&recipients.m_pElements, sizeof(recipients.m_pElements));

					const std::uint32_t bits = static_cast<std::uint32_t>(packed->bits);
					const std::size_t byteCount = static_cast<std::size_t>((bits + 7u) >> 3);
					if (byteCount > 1024u * 1024u ||
						(byteCount > 0 && (!packed->data || !IsReadableMemory(packed->data, byteCount))))
					{
						error = "a client baseline payload is unreadable or exceeds the checkpoint limit";
						return false;
					}

					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&packed->serverClass, sizeof(packed->serverClass));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&packed->clientClass, sizeof(packed->clientClass));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&packed->entityIndex, sizeof(packed->entityIndex));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&packed->referenceCount, sizeof(packed->referenceCount));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&packed->bits, sizeof(packed->bits));
					// These two bitfields carry snapshot-creation semantics. They are
					// not restored, so include them in the mutation guard.
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						&packed->snapshotFlags, sizeof(packed->snapshotFlags));
					result.baselineFingerprint = HashCheckpointBytes(result.baselineFingerprint,
						packed->data, byteCount);
					++result.baselineCount;
					result.baselineBytes += byteCount;
				}
			}

			if (state->numServerClasses < 0 || state->numServerClasses > 1024 ||
				state->serverClassBits < 0 || state->serverClassBits > 32 ||
				(state->numServerClasses > 0 &&
					(!state->serverClasses || !IsReadableMemory(state->serverClasses,
						static_cast<std::size_t>(state->numServerClasses) * sizeof(ServerClassInfoProbeLayout)))))
			{
				error = "client server-class registry is missing or outside supported bounds";
				return false;
			}
			result.serverClassArrayAddress = reinterpret_cast<std::uintptr_t>(state->serverClasses);
			result.serverClassCount = state->numServerClasses;
			result.serverClassBits = state->serverClassBits;
			result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
				&result.serverClassCount, sizeof(result.serverClassCount));
			result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
				&result.serverClassBits, sizeof(result.serverClassBits));
			for (int i = 0; i < state->numServerClasses; ++i)
			{
				const ServerClassInfoProbeLayout &info = state->serverClasses[i];
				if (!info.clientClass)
				{
					error = "client server-class registry contains a null ClientClass";
					return false;
				}
				std::string className, tableName;
				if (!ReadSmallCString(info.className, className, 256) ||
					!ReadSmallCString(info.dataTableName, tableName, 256))
				{
					error = "client server-class registry contains an unreadable name";
					return false;
				}
				result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
					&info.clientClass, sizeof(info.clientClass));
				result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
					&info.instanceBaselineIndex, sizeof(info.instanceBaselineIndex));
				const std::uint32_t classNameLength = static_cast<std::uint32_t>(className.size());
				const std::uint32_t tableNameLength = static_cast<std::uint32_t>(tableName.size());
				result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
					&classNameLength, sizeof(classNameLength));
				result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
					className.data(), className.size());
				result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
					&tableNameLength, sizeof(tableNameLength));
				result.serverClassFingerprint = HashCheckpointBytes(result.serverClassFingerprint,
					tableName.data(), tableName.size());
			}
			return true;
		}

		static bool ValidateRestore(std::uintptr_t address, const ClientNetworkStateCheckpoint &saved,
			std::string &error)
		{
			ClientNetworkStateCheckpoint current;
			if (!Capture(address, current, error)) return false;
			if (current.clientStateAddress != saved.clientStateAddress ||
				current.netChannelAddress != saved.netChannelAddress)
			{
				error = "client state or network-channel identity changed since checkpoint capture";
				return false;
			}
			if (current.serverCount != saved.serverCount || current.signonState != saved.signonState ||
				current.maxClients != saved.maxClients || current.playerSlot != saved.playerSlot)
			{
				error = "client signon/server identity changed since checkpoint capture";
				return false;
			}
			if (current.baselineFingerprint != saved.baselineFingerprint ||
				current.baselineCount != saved.baselineCount || current.baselineBytes != saved.baselineBytes)
			{
				error = "client entity baselines changed since checkpoint capture";
				return false;
			}
			if (current.serverClassArrayAddress != saved.serverClassArrayAddress ||
				current.serverClassFingerprint != saved.serverClassFingerprint ||
				current.serverClassCount != saved.serverClassCount ||
				current.serverClassBits != saved.serverClassBits)
			{
				error = "client server-class registry changed since checkpoint capture";
				return false;
			}

			using namespace Scrub001EngineAbi;
			auto *state = reinterpret_cast<CBaseClientStatePrefix *>(address);
			if (!IsWritableMemory(reinterpret_cast<const void *>(saved.netChannelAddress + 0x0C), 3 * sizeof(int)) ||
				!IsWritableMemory(&state->currentSequence, sizeof(state->currentSequence)) ||
				!IsWritableMemory(&state->clockDrift, sizeof(state->clockDrift)) ||
				!IsWritableMemory(&state->deltaTick, sizeof(state->deltaTick)) ||
				!IsWritableMemory(&state->paused, sizeof(state->paused)) ||
				!IsWritableMemory(&state->pausedExpireTime, sizeof(state->pausedExpireTime)) ||
				!IsWritableMemory(&state->viewEntity, sizeof(state->viewEntity)))
			{
				error = "client delta/clock state fields are not writable";
				return false;
			}
			return true;
		}

		static void RestoreScalars(std::uintptr_t address, const ClientNetworkStateCheckpoint &saved)
		{
			using namespace Scrub001EngineAbi;
			auto *state = reinterpret_cast<CBaseClientStatePrefix *>(address);
			std::memcpy(&state->currentSequence, &saved.currentSequence, sizeof(saved.currentSequence));
			std::memcpy(&state->clockDrift, &saved.clockDrift, sizeof(saved.clockDrift));
			std::memcpy(&state->deltaTick, &saved.deltaTick, sizeof(saved.deltaTick));
			std::memcpy(&state->paused, &saved.paused, sizeof(saved.paused));
			std::memcpy(&state->pausedExpireTime, &saved.pausedExpireTime, sizeof(saved.pausedExpireTime));
			std::memcpy(&state->viewEntity, &saved.viewEntity, sizeof(saved.viewEntity));
			auto *netChannel = reinterpret_cast<INetChannelProbe *>(state->netChannel);
			netChannel->SetSequenceData(saved.netOutSequence, saved.netInSequence, saved.netOutSequenceAck);
		}
	};

	struct StandardRecvProxySet
	{
		RecvVarProxyFn int32ToInt8 = nullptr;
		RecvVarProxyFn int32ToInt16 = nullptr;
		RecvVarProxyFn int32ToInt32 = nullptr;
		RecvVarProxyFn floatToFloat = nullptr;
		RecvVarProxyFn vectorToVector = nullptr;
		RecvVarProxyFn vectorXYToVectorXY = nullptr;
		RecvVarProxyFn stringToString = nullptr;
		RecvVarProxyFn int32MinusOneToInt32 = nullptr;
		RecvVarProxyFn encodedHandleToInt32 = nullptr;
		DataTableRecvVarProxyFn staticDataTable = nullptr;
		DataTableRecvVarProxyFn indexedDataTable = nullptr;
		RecvVarProxyFn indexedLeafArray = nullptr;
	};

	bool ValidateClientFunctionBytes(HMODULE client, std::uint32_t rva,
		const std::uint8_t *expected, std::size_t length, std::string &error)
	{
		if (!client || !expected || length == 0 || rva > 0x0130e000 ||
			length > 0x0130e000 - rva)
		{
			error = "standard receive-proxy function range is invalid";
			return false;
		}
		std::array<std::uint8_t, 64> actual{};
		if (length > actual.size() ||
			!SafeRead(reinterpret_cast<std::uintptr_t>(client) + rva, actual) ||
			std::memcmp(actual.data(), expected, length) != 0)
		{
			error = "client function bytes differ from the verified TF2 target";
			return false;
		}
		return true;
	}

	bool ReadStandardRecvProxySet(StandardRecvProxySet &set, std::string &error)
	{
		HMODULE client = GetModuleHandleA("client.dll");
		if (!client)
		{
			error = "client.dll is not loaded while resolving standard receive proxies";
			return false;
		}
		const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(client);
		std::uintptr_t values[5]{};
		for (std::size_t i = 0; i < 5; ++i)
		{
			if (!SafeRead(base + 0x00FCF858 + i * sizeof(void *), values[i]))
			{
				error = "client standard receive-proxy table is unreadable";
				return false;
			}
		}
		const std::uintptr_t expected[5] = {
			base + 0x002680F0, // RecvProxy_Int32ToInt8
			base + 0x002680E0, // RecvProxy_Int32ToInt16
			base + 0x00222210, // RecvProxy_Int32ToInt32
			base + 0x00222210, // RecvProxy_FloatToFloat (identical machine code)
			base + 0x00268140  // RecvProxy_VectorToVector
		};
		for (std::size_t i = 0; i < 5; ++i)
		{
			if (values[i] != expected[i])
			{
				error = "client standard receive-proxy table differs from the verified TF2 build";
				return false;
			}
		}
		set.int32ToInt8 = reinterpret_cast<RecvVarProxyFn>(values[0]);
		set.int32ToInt16 = reinterpret_cast<RecvVarProxyFn>(values[1]);
		set.int32ToInt32 = reinterpret_cast<RecvVarProxyFn>(values[2]);
		set.floatToFloat = reinterpret_cast<RecvVarProxyFn>(values[3]);
		set.vectorToVector = reinterpret_cast<RecvVarProxyFn>(values[4]);
		set.vectorXYToVectorXY = reinterpret_cast<RecvVarProxyFn>(base + 0x00268160);
		set.stringToString = reinterpret_cast<RecvVarProxyFn>(base + 0x00268100);

		// The VectorXY and StringToString functions are not members of
		// CStandardRecvProxies. Verify their exact target code before accepting them.
		static constexpr std::uint8_t kVectorXYProxyBytes[] = {
			0x8B, 0x41, 0x08, 0x41, 0x89, 0x00, 0x8B, 0x41,
			0x0C, 0x41, 0x89, 0x40, 0x04, 0xC3
		};
		if (!ValidateClientFunctionBytes(client, 0x00268160,
			kVectorXYProxyBytes, sizeof(kVectorXYProxyBytes), error))
			return false;

		// RecvProxy_StringToString copies from DVariant::m_pString into the
		// RecvProp-declared fixed buffer and guarantees the final byte is NUL.
		static constexpr std::uint8_t kStringToStringProxyBytes[] = {
			0x48, 0x8B, 0x01, 0x83, 0x78, 0x10, 0x00, 0x7E,
			0x34, 0x45, 0x33, 0xD2, 0x45, 0x8B, 0xCA, 0x90
		};
		if (!ValidateClientFunctionBytes(client, 0x00268100,
			kStringToStringProxyBytes, sizeof(kStringToStringProxyBytes), error))
			return false;

		// Default RecvPropDataTable resolver: *pOut = pData.
		static constexpr std::uint8_t kStaticDataTableProxyBytes[] = {
			0x4C, 0x89, 0x02, 0xC3
		};
		if (!ValidateClientFunctionBytes(client, 0x00267C50,
			kStaticDataTableProxyBytes, sizeof(kStaticDataTableProxyBytes), error))
			return false;
		set.staticDataTable = reinterpret_cast<DataTableRecvVarProxyFn>(base + 0x00267C50);

		// This target-build wrapper resolves an indexed child table without
		// mutating the entity: it calculates *(pData + pointerOffset) +
		// elementStride * multiplier, then tail-calls the verified static
		// resolver stored at extra-data +0.
		static constexpr std::uint8_t kIndexedDataTableProxyBytes[] = {
			0x4C, 0x8B, 0x59, 0x18, 0x4D, 0x8B, 0xD0, 0x8B,
			0x41, 0x4C, 0x41, 0x0F, 0xAF, 0x43, 0x20, 0x4C,
			0x63, 0xC0, 0x49, 0x63, 0x43, 0x24, 0x4E, 0x03,
			0x04, 0x10, 0x49, 0xFF, 0x23
		};
		if (!ValidateClientFunctionBytes(client, 0x002686B0,
			kIndexedDataTableProxyBytes, sizeof(kIndexedDataTableProxyBytes), error))
			return false;
		set.indexedDataTable = reinterpret_cast<DataTableRecvVarProxyFn>(base + 0x002686B0);

		// Indexed leaf-array wrapper: resolve an element destination from the
		// parent structure and delegate the four-byte value transform. Mirror
		// its arithmetic instead of invoking the wrapper during capture/restore.
		static constexpr std::uint8_t kIndexedLeafArrayProxyBytes[] = {
			0x48, 0x8B, 0x01, 0x4D, 0x8B, 0xD8, 0x4C, 0x8B,
			0x50, 0x18, 0x44, 0x8B, 0x48, 0x4C, 0x45, 0x0F,
			0xAF, 0x4A, 0x20, 0x49, 0x63, 0x42, 0x24, 0x4D,
			0x63, 0xC1, 0x4C, 0x03, 0x04, 0x10, 0x49, 0x8B,
			0xD3, 0x49, 0xFF, 0x62, 0x08
		};
		if (!ValidateClientFunctionBytes(client, 0x00268680,
			kIndexedLeafArrayProxyBytes, sizeof(kIndexedLeafArrayProxyBytes), error))
			return false;
		set.indexedLeafArray = reinterpret_cast<RecvVarProxyFn>(base + 0x00268680);

		// These target-build integer callbacks each write exactly one decoded
		// 32-bit value to pOut. They make no calls and perform no other writes.
		static constexpr std::uint8_t kInt32MinusOneProxyBytes[] = {
			0x8B, 0x41, 0x08, 0xFF, 0xC8, 0x41, 0x89, 0x00, 0xC3
		};
		if (!ValidateClientFunctionBytes(client, 0x0030A640,
			kInt32MinusOneProxyBytes, sizeof(kInt32MinusOneProxyBytes), error))
			return false;
		set.int32MinusOneToInt32 = reinterpret_cast<RecvVarProxyFn>(base + 0x0030A640);

		static constexpr std::uint8_t kEncodedHandleProxyBytes[] = {
			0x8B, 0x51, 0x08, 0x81, 0xFA, 0xFF, 0xFF, 0x1F,
			0x00, 0x75, 0x08, 0x41, 0xC7, 0x00, 0xFF, 0xFF,
			0xFF, 0xFF, 0xC3, 0x8B, 0xC2, 0x81, 0xE2, 0xFF,
			0x07, 0x00, 0x00, 0xC1, 0xE0, 0x05, 0x25, 0x00,
			0x00, 0xFF, 0xFF, 0x0B, 0xC2, 0x41, 0x89, 0x00,
			0xC3
		};
		if (!ValidateClientFunctionBytes(client, 0x0030A680,
			kEncodedHandleProxyBytes, sizeof(kEncodedHandleProxyBytes), error))
			return false;
		set.encodedHandleToInt32 = reinterpret_cast<RecvVarProxyFn>(base + 0x0030A680);
		return true;
	}

	bool ResolveIndexedLeafArrayDestination(const RecvProp *prop, const std::uint8_t *tableBase,
		const StandardRecvProxySet &standardProxies, void *&destination, std::string &reason)
	{
		destination = nullptr;
		reason.clear();
		if (!prop || !tableBase || !standardProxies.indexedLeafArray ||
			!standardProxies.encodedHandleToInt32 ||
			!IsReadableMemory(prop, sizeof(RecvProp)))
		{
			reason = "indexed leaf-array resolver inputs are incomplete";
			return false;
		}
		if (prop->GetProxyFn() != standardProxies.indexedLeafArray ||
			prop->GetType() != DPT_Int)
		{
			reason = "indexed leaf-array property does not use the verified integer wrapper";
			return false;
		}

		const std::uintptr_t extraAddress = reinterpret_cast<std::uintptr_t>(prop->m_pExtraData);
		if (!extraAddress || !IsReadableMemory(reinterpret_cast<const void *>(extraAddress), 0x2C))
		{
			reason = "indexed leaf-array extra-data block is unreadable";
			return false;
		}

		RecvVarProxyFn delegate = nullptr;
		std::int32_t multiplier = 0;
		std::int32_t pointerOffset = 0;
		std::int32_t elementLimit = 0;
		if (!SafeRead(extraAddress + 0x08, delegate) ||
			!SafeRead(extraAddress + 0x20, multiplier) ||
			!SafeRead(extraAddress + 0x24, pointerOffset) ||
			!SafeRead(extraAddress + 0x28, elementLimit))
		{
			reason = "indexed leaf-array metadata could not be read";
			return false;
		}
		if (delegate != standardProxies.encodedHandleToInt32)
		{
			reason = "indexed leaf-array delegate is not the verified encoded-handle transform";
			return false;
		}
		// The verified delegate writes one 32-bit handle. Do not generalize this
		// resolver to other destination widths or callback implementations.
		if (multiplier != static_cast<std::int32_t>(sizeof(std::uint32_t)))
		{
			reason = "indexed leaf-array element multiplier is not four bytes";
			return false;
		}
		if (pointerOffset < 0 ||
			pointerOffset > (1 << 20) - static_cast<int>(sizeof(void *)) ||
			(pointerOffset % static_cast<int>(alignof(void *))) != 0)
		{
			reason = "indexed leaf-array pointer offset is outside supported aligned bounds";
			return false;
		}

		const int elementIndex = prop->GetElementStride();
		if (elementLimit <= 0 || elementLimit > 4096 ||
			elementIndex < 0 || elementIndex >= elementLimit)
		{
			reason = "indexed leaf-array element index is outside its declared limit";
			return false;
		}
		const std::int64_t scaledOffset =
			static_cast<std::int64_t>(elementIndex) * static_cast<std::int64_t>(multiplier);
		if (scaledOffset < 0 ||
			scaledOffset > (1 << 20) - static_cast<int>(sizeof(std::uint32_t)))
		{
			reason = "indexed leaf-array computed element offset is outside supported bounds";
			return false;
		}

		const std::uintptr_t tableAddress = reinterpret_cast<std::uintptr_t>(tableBase);
		if (tableAddress > (std::numeric_limits<std::uintptr_t>::max)() -
			static_cast<std::uintptr_t>(pointerOffset))
		{
			reason = "indexed leaf-array pointer-field address overflows";
			return false;
		}
		const std::uintptr_t memoryHeaderAddress =
			tableAddress + static_cast<std::uintptr_t>(pointerOffset);
		// The corresponding target length-proxy path shows this field is the
		// pointer member of a CUtlMemory-style header: allocation count at +8,
		// grow size at +12. Validate the existing allocation without invoking
		// the mutating length-proxy callback or any allocator.
		if (!IsReadableMemory(reinterpret_cast<const void *>(memoryHeaderAddress), 0x10))
		{
			reason = "indexed leaf-array memory header is unreadable";
			return false;
		}

		void *arrayBase = nullptr;
		std::int32_t allocationCount = 0;
		std::int32_t growSize = 0;
		if (!SafeRead(memoryHeaderAddress, arrayBase) ||
			!SafeRead(memoryHeaderAddress + 0x08, allocationCount) ||
			!SafeRead(memoryHeaderAddress + 0x0C, growSize))
		{
			reason = "indexed leaf-array memory header fields could not be read";
			return false;
		}
		if (!arrayBase)
		{
			reason = "indexed leaf-array backing pointer is null";
			return false;
		}
		if (allocationCount <= elementIndex || allocationCount > 4096 ||
			growSize < -1 || growSize > 4096)
		{
			reason = "indexed leaf-array element is outside its validated allocation";
			return false;
		}

		const std::uintptr_t arrayAddress = reinterpret_cast<std::uintptr_t>(arrayBase);
		if (arrayAddress > (std::numeric_limits<std::uintptr_t>::max)() -
			static_cast<std::uintptr_t>(scaledOffset))
		{
			reason = "indexed leaf-array destination address overflows";
			return false;
		}
		const std::uintptr_t destinationAddress =
			arrayAddress + static_cast<std::uintptr_t>(scaledOffset);
		if (!IsReadableMemory(reinterpret_cast<const void *>(destinationAddress), sizeof(std::uint32_t)))
		{
			reason = "indexed leaf-array destination is unreadable";
			return false;
		}
		destination = reinterpret_cast<void *>(destinationAddress);
		return true;
	}

	bool CaptureRecvLeaf(const RecvProp *prop, std::uint8_t *tableBase,
		const std::vector<const RecvProp *> &tablePath, int offset, int elementIndex,
		const StandardRecvProxySet &standardProxies, CheckpointEntity &entity, std::string &error)
	{
		CheckpointProperty property;
		property.tablePath = tablePath;
		property.prop = prop;
		property.leafOffset = offset;
		property.elementIndex = elementIndex;
		property.type = static_cast<int>(prop->GetType());
		property.proxyFunction = prop->GetProxyFn();

		void *resolvedDestination = nullptr;
		std::uint8_t *destination = nullptr;
		property.indexedLeafArray = property.proxyFunction == standardProxies.indexedLeafArray;
		if (property.indexedLeafArray)
		{
			std::string resolverReason;
			if (!ResolveIndexedLeafArrayDestination(prop, tableBase, standardProxies,
				resolvedDestination, resolverReason))
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
					resolverReason.c_str(), reinterpret_cast<std::uintptr_t>(property.proxyFunction));
				return true;
			}
			destination = static_cast<std::uint8_t *>(resolvedDestination);
		}

		std::size_t size = 0;
		const std::uintptr_t proxyAddress = reinterpret_cast<std::uintptr_t>(property.proxyFunction);
		switch (property.type)
		{
		case DPT_Int:
			if (property.indexedLeafArray) size = sizeof(std::uint32_t);
			else if (property.proxyFunction == standardProxies.int32ToInt8) size = 1;
			else if (property.proxyFunction == standardProxies.int32ToInt16) size = 2;
			else if (property.proxyFunction == standardProxies.int32ToInt32 ||
				property.proxyFunction == standardProxies.int32MinusOneToInt32 ||
				property.proxyFunction == standardProxies.encodedHandleToInt32) size = 4;
			else
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
					"custom integer receive proxy has unknown destination width or side effects", proxyAddress);
				return true;
			}
			break;
		case DPT_Float:
			if (property.proxyFunction && property.proxyFunction != standardProxies.floatToFloat)
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
					"custom float receive proxy is not yet modeled", proxyAddress);
				return true;
			}
			size = sizeof(float);
			break;
		case DPT_Vector:
			if (property.proxyFunction && property.proxyFunction != standardProxies.vectorToVector)
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
					"custom vector receive proxy is not yet modeled", proxyAddress);
				return true;
			}
			size = sizeof(float) * 3;
			break;
		case DPT_VectorXY:
			if (property.proxyFunction && property.proxyFunction != standardProxies.vectorXYToVectorXY)
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
					"custom VectorXY receive proxy is not yet modeled", proxyAddress);
				return true;
			}
			size = sizeof(float) * 2;
			break;
		case DPT_String:
			if (property.proxyFunction != standardProxies.stringToString ||
				prop->m_StringBufferSize <= 0 || prop->m_StringBufferSize > 4096)
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
					"string proxy is custom or its fixed buffer size is outside 1..4096", proxyAddress);
				return true;
			}
			size = static_cast<std::size_t>(prop->m_StringBufferSize);
			break;
		default:
			RecordUnsupportedProperty(entity, prop, tablePath, offset, elementIndex,
				"receive property type is not supported by the checkpoint prototype", proxyAddress);
			return true;
		}
		property.storageSize = size;

		if (!destination) destination = tableBase + offset;
		if (offset < 0 || offset > (1 << 20) || !IsReadableMemory(destination, size))
		{
			error = "a receive-table property points outside readable entity memory";
			return false;
		}
		property.value.resize(size);
		std::memcpy(property.value.data(), destination, size);
		entity.fingerprint = HashCheckpointBytes(entity.fingerprint, &property.type, sizeof(property.type));
		entity.fingerprint = HashCheckpointBytes(entity.fingerprint, &property.storageSize, sizeof(property.storageSize));
		entity.fingerprint = HashCheckpointBytes(entity.fingerprint, &property.proxyFunction, sizeof(property.proxyFunction));
		entity.fingerprint = HashCheckpointBytes(entity.fingerprint, property.value.data(), property.value.size());
		entity.properties.push_back(std::move(property));
		return true;
	}


	// Resolve only the exact indexed DataTable wrapper verified above. Unlike
	// arbitrary custom callbacks, this wrapper performs bounded pointer/stride
	// arithmetic and tail-calls the already-verified static resolver. Mirror
	// that calculation here rather than invoking a function pointer from
	// RecvProp metadata during capture.
	bool ResolveIndexedDataTableBase(const RecvProp *prop, std::uint8_t *tableBase,
		int offset, const StandardRecvProxySet &standardProxies,
		void *&childBase, std::string &reason)
	{
		childBase = nullptr;
		reason.clear();
		if (!prop || !tableBase || !standardProxies.staticDataTable)
		{
			reason = "indexed data-table resolver inputs are incomplete";
			return false;
		}

		const std::uintptr_t extraAddress = reinterpret_cast<std::uintptr_t>(prop->m_pExtraData);
		if (!extraAddress || !IsReadableMemory(reinterpret_cast<const void *>(extraAddress), 0x2C))
		{
			reason = "indexed data-table resolver extra-data block is unreadable";
			return false;
		}

		DataTableRecvVarProxyFn delegate = nullptr;
		std::int32_t multiplier = 0;
		std::int32_t pointerOffset = 0;
		std::int32_t elementLimit = 0;
		if (!SafeRead(extraAddress, delegate) ||
			!SafeRead(extraAddress + 0x20, multiplier) ||
			!SafeRead(extraAddress + 0x24, pointerOffset) ||
			!SafeRead(extraAddress + 0x28, elementLimit))
		{
			reason = "indexed data-table resolver metadata could not be read";
			return false;
		}
		if (delegate != standardProxies.staticDataTable)
		{
			reason = "indexed data-table resolver delegate is not the verified static resolver";
			return false;
		}
		if (multiplier <= 0 || multiplier > 65536)
		{
			reason = "indexed data-table resolver stride multiplier is outside supported bounds";
			return false;
		}
		if (pointerOffset < 0 || pointerOffset > (1 << 20) - static_cast<int>(sizeof(void *)))
		{
			reason = "indexed data-table resolver pointer offset is outside supported bounds";
			return false;
		}
		const int elementStride = prop->GetElementStride();
		if (elementLimit <= 0 || elementLimit > 4096 ||
			elementStride < 0 || elementStride >= elementLimit)
		{
			reason = "indexed data-table property index is outside its declared element limit";
			return false;
		}

		// The target's IMUL is a signed 32-bit operation followed by sign
		// extension. Refuse overflow instead of reproducing wrapped arithmetic.
		const std::int64_t scaledOffset =
			static_cast<std::int64_t>(elementStride) * static_cast<std::int64_t>(multiplier);
		if (scaledOffset < 0 ||
			scaledOffset > (1 << 20) ||
			scaledOffset > (std::numeric_limits<std::int32_t>::max)())
		{
			reason = "indexed data-table resolver computed offset is outside supported bounds";
			return false;
		}

		const std::uintptr_t baseAddress = reinterpret_cast<std::uintptr_t>(tableBase);
		if (offset < 0 || offset > (1 << 20) ||
			baseAddress > (std::numeric_limits<std::uintptr_t>::max)() - static_cast<std::uintptr_t>(offset))
		{
			reason = "indexed data-table property base address is outside supported bounds";
			return false;
		}
		const std::uintptr_t dataAddress = baseAddress + static_cast<std::uintptr_t>(offset);
		if (dataAddress > (std::numeric_limits<std::uintptr_t>::max)() - static_cast<std::uintptr_t>(pointerOffset))
		{
			reason = "indexed data-table backing-pointer address overflows";
			return false;
		}
		const std::uintptr_t pointerAddress = dataAddress + static_cast<std::uintptr_t>(pointerOffset);
		void *arrayBase = nullptr;
		if (!SafeRead(pointerAddress, arrayBase))
		{
			reason = "indexed data-table backing pointer is unreadable";
			return false;
		}
		if (!arrayBase) return true;

		const std::uintptr_t arrayAddress = reinterpret_cast<std::uintptr_t>(arrayBase);
		if (arrayAddress > (std::numeric_limits<std::uintptr_t>::max)() -
			static_cast<std::uintptr_t>(scaledOffset))
		{
			reason = "indexed data-table child address overflows";
			return false;
		}
		const std::uintptr_t resolvedAddress = arrayAddress + static_cast<std::uintptr_t>(scaledOffset);
		if (!IsReadableMemory(reinterpret_cast<const void *>(resolvedAddress), sizeof(void *)))
		{
			reason = "indexed data-table child address is unreadable";
			return false;
		}
		childBase = reinterpret_cast<void *>(resolvedAddress);
		return true;
	}

	bool WalkRecvTable(RecvTable *table, std::uint8_t *tableBase, int objectId,
		std::vector<const RecvProp *> &tablePath, std::set<const RecvTable *> &activeTables,
		const StandardRecvProxySet &standardProxies, CheckpointEntity &entity, std::string &error, int depth = 0)
	{
		if (!table || depth > 24 || !IsReadableMemory(table, sizeof(RecvTable)))
		{
			error = "invalid/over-deep receive-table hierarchy";
			return false;
		}
		if (!activeTables.insert(table).second)
		{
			error = "receive-table hierarchy contains a cycle";
			return false;
		}

		const int count = table->GetNumProps();
		if (count < 0 || count > 8192)
		{
			activeTables.erase(table);
			error = "receive table reports an unreasonable property count";
			return false;
		}

		for (int i = 0; i < count; ++i)
		{
			RecvProp *prop = table->GetPropByIndex(i);
			if (!prop || !IsReadableMemory(prop, sizeof(RecvProp)))
			{
				activeTables.erase(table);
				error = "receive-table property descriptor is unreadable";
				return false;
			}
			const int offset = prop->GetOffset();
			const int type = static_cast<int>(prop->GetType());
			if (offset < 0 || offset > (1 << 20))
			{
				RecordUnsupportedProperty(entity, prop, tablePath, offset, -1,
					"receive property offset is outside the supported 0..1MiB range",
					reinterpret_cast<std::uintptr_t>(prop->GetProxyFn()));
				continue;
			}

			if (type == DPT_DataTable)
			{
				RecvTable *child = prop->GetDataTable();
				DataTableRecvVarProxyFn proxy = prop->GetDataTableProxyFn();
				if (!child)
				{
					RecordUnsupportedProperty(entity, prop, tablePath, offset, -1,
						"data-table property has no child RecvTable",
						reinterpret_cast<std::uintptr_t>(proxy));
					continue;
				}

				void *childBase = nullptr;
				if (proxy == standardProxies.staticDataTable)
				{
					proxy(prop, &childBase, tableBase + offset, objectId);
				}
				else if (proxy == standardProxies.indexedDataTable)
				{
					std::string resolverReason;
					if (!ResolveIndexedDataTableBase(prop, tableBase, offset,
						standardProxies, childBase, resolverReason))
					{
						RecordUnsupportedProperty(entity, prop, tablePath, offset, -1,
							resolverReason.c_str(), reinterpret_cast<std::uintptr_t>(proxy));
						continue;
					}
				}
				else
				{
					// Other pointer/data-table callbacks may allocate, mutate, or
					// resolve unrelated storage. Keep them fail-closed.
					RecordUnsupportedProperty(entity, prop, tablePath, offset, -1,
						"custom data-table resolver is not a verified read-only resolver",
						reinterpret_cast<std::uintptr_t>(proxy));
					continue;
				}
				if (!childBase) continue;
				if (!IsReadableMemory(childBase, sizeof(void *)))
				{
					activeTables.erase(table);
					error = "data-table receive proxy returned an unreadable child base";
					return false;
				}
				tablePath.push_back(prop);
				const bool ok = WalkRecvTable(child, static_cast<std::uint8_t *>(childBase), objectId,
					tablePath, activeTables, standardProxies, entity, error, depth + 1);
				tablePath.pop_back();
				if (!ok)
				{
					activeTables.erase(table);
					return false;
				}
			}
			else if (type == DPT_Array)
			{
				if (prop->m_ArrayLengthProxy)
				{
					// A dynamic array-length callback can carry independent client
					// state which the current checkpoint does not save.
					RecordUnsupportedProperty(entity, prop, tablePath, offset, -1,
						"dynamic array-length callback is not captured",
						reinterpret_cast<std::uintptr_t>(prop->m_ArrayLengthProxy));
					continue;
				}
				RecvProp *elementProp = prop->GetArrayProp();
				const int elements = prop->GetNumElements();
				const int stride = prop->GetElementStride();
				if (!elementProp || elements < 0 || elements > 4096 || stride <= 0 || stride > 4096)
				{
					RecordUnsupportedProperty(entity, prop, tablePath, offset, -1,
						"array element descriptor/count/stride is outside supported bounds",
						reinterpret_cast<std::uintptr_t>(prop->GetProxyFn()));
					continue;
				}
				for (int element = 0; element < elements; ++element)
				{
					if (!CaptureRecvLeaf(elementProp, tableBase, tablePath, offset + element * stride,
						element, standardProxies, entity, error))
					{
						activeTables.erase(table);
						return false;
					}
				}
			}
			else if (!CaptureRecvLeaf(prop, tableBase, tablePath, offset, 0, standardProxies, entity, error))
			{
				activeTables.erase(table);
				return false;
			}
		}

		activeTables.erase(table);
		return true;
	}

	std::uint64_t EntitySetFingerprint(const std::vector<CheckpointEntity> &entities)
	{
		std::uint64_t hash = 14695981039346656037ull;
		for (const CheckpointEntity &entity : entities)
		{
			hash = HashCheckpointBytes(hash, &entity.entityIndex, sizeof(entity.entityIndex));
			hash = HashCheckpointBytes(hash, &entity.classId, sizeof(entity.classId));
			hash = HashCheckpointBytes(hash, &entity.handle, sizeof(entity.handle));
			hash = HashCheckpointBytes(hash, &entity.dormant, sizeof(entity.dormant));
			hash = HashCheckpointBytes(hash, &entity.fingerprint, sizeof(entity.fingerprint));
		}
		return hash;
	}

	struct ClientGlobalTimeCheckpoint
	{
		bool valid = false;
		std::uintptr_t clientModuleBase = 0;
		std::uintptr_t globalVarsAddress = 0;
		int serverTick = -1;
		float renderCurtime = 0.0f;
		int renderTickcount = 0;
		float renderInterpolationAmount = 0.0f;
		float intervalPerTick = 0.0f;
		float lastPacketTimestamp = 0.0f;
	};

	bool CaptureClientGlobalTime(ClientGlobalTimeCheckpoint &result, int serverTick, std::string &error)
	{
		result = ClientGlobalTimeCheckpoint{};
		HMODULE client = GetModuleHandleA("client.dll");
		if (!client)
		{
			error = "client.dll is not loaded while capturing client time context";
			return false;
		}
		const std::uintptr_t moduleBase = reinterpret_cast<std::uintptr_t>(client);
		std::uintptr_t globalVarsAddress = 0;
		float lastPacketTimestamp = 0.0f;
		if (!SafeRead(moduleBase + 0x00FCDB58, globalVarsAddress))
		{
			error = "client gpGlobals pointer slot at RVA 0x00FCDB58 is unreadable";
			return false;
		}
		if (!SafeRead(moduleBase + 0x010E71C8, lastPacketTimestamp))
		{
			error = "client last-packet timestamp at RVA 0x010E71C8 is unreadable";
			return false;
		}
		if (!globalVarsAddress ||
			!IsReadableMemory(reinterpret_cast<const void *>(globalVarsAddress),
				sizeof(Scrub001EngineAbi::CGlobalVarsBaseProbeLayout)))
		{
			std::ostringstream message;
			message << "the live gpGlobals pointer does not reference a readable CGlobalVarsBase (address=0x"
				<< std::hex << globalVarsAddress << ")";
			error = message.str();
			return false;
		}

		auto *globals = reinterpret_cast<Scrub001EngineAbi::CGlobalVarsBaseProbeLayout *>(globalVarsAddress);
		if (!globals->isClient || globals->timestampNetworkingBase != 100 ||
			globals->timestampRandomizeWindow != 32 ||
			!std::isfinite(globals->curtime) ||
			!std::isfinite(globals->interpolationAmount) ||
			!std::isfinite(globals->intervalPerTick) ||
			!std::isfinite(lastPacketTimestamp) ||
			globals->intervalPerTick <= 0.0f || globals->intervalPerTick > 1.0f ||
			globals->interpolationAmount < 0.0f || globals->interpolationAmount > 1.0f ||
			serverTick < 0)
		{
			error = "client global-vars time fields do not match the verified TF2 client layout";
			return false;
		}
		if (!IsWritableMemory(&globals->curtime, sizeof(globals->curtime)) ||
			!IsWritableMemory(&globals->tickcount, sizeof(globals->tickcount)) ||
			!IsWritableMemory(&globals->interpolationAmount, sizeof(globals->interpolationAmount)) ||
			!IsWritableMemory(reinterpret_cast<const void *>(moduleBase + 0x010E71C8),
				sizeof(lastPacketTimestamp)))
		{
			error = "client global-vars time destinations are not writable";
			return false;
		}

		result.valid = true;
		result.clientModuleBase = moduleBase;
		result.globalVarsAddress = globalVarsAddress;
		result.serverTick = serverTick;
		result.renderCurtime = globals->curtime;
		result.renderTickcount = globals->tickcount;
		result.renderInterpolationAmount = globals->interpolationAmount;
		result.intervalPerTick = globals->intervalPerTick;
		result.lastPacketTimestamp = lastPacketTimestamp;
		return true;
	}

	bool ValidateClientGlobalTimeRestore(const ClientGlobalTimeCheckpoint &saved, std::string &error)
	{
		if (!saved.valid || saved.serverTick < 0)
		{
			error = "checkpoint has no valid client global-time context";
			return false;
		}
		HMODULE client = GetModuleHandleA("client.dll");
		if (!client || reinterpret_cast<std::uintptr_t>(client) != saved.clientModuleBase)
		{
			error = "client module identity changed since global-time capture";
			return false;
		}
		std::uintptr_t currentGlobalsAddress = 0;
		if (!SafeRead(saved.clientModuleBase + 0x00FCDB58, currentGlobalsAddress))
		{
			error = "client gpGlobals pointer slot at RVA 0x00FCDB58 is unreadable";
			return false;
		}
		if (currentGlobalsAddress != saved.globalVarsAddress)
		{
			error = "gpGlobals identity changed since checkpoint capture";
			return false;
		}
		if (!currentGlobalsAddress ||
			!IsReadableMemory(reinterpret_cast<const void *>(currentGlobalsAddress),
				sizeof(Scrub001EngineAbi::CGlobalVarsBaseProbeLayout)))
		{
			error = "the live gpGlobals pointer no longer references a readable CGlobalVarsBase";
			return false;
		}
		auto *globals = reinterpret_cast<Scrub001EngineAbi::CGlobalVarsBaseProbeLayout *>(currentGlobalsAddress);
		float currentPacketTimestamp = 0.0f;
		if (!SafeRead(saved.clientModuleBase + 0x010E71C8, currentPacketTimestamp) ||
			!globals->isClient || globals->timestampNetworkingBase != 100 ||
			globals->timestampRandomizeWindow != 32 ||
			!std::isfinite(globals->intervalPerTick) ||
			std::fabs(globals->intervalPerTick - saved.intervalPerTick) > 0.000001f ||
			!std::isfinite(currentPacketTimestamp) ||
			!std::isfinite(saved.lastPacketTimestamp) ||
			!std::isfinite(saved.renderCurtime) ||
			!std::isfinite(saved.renderInterpolationAmount))
		{
			error = "client global-time context no longer matches the captured demo tick interval";
			return false;
		}
		if (!IsWritableMemory(&globals->curtime, sizeof(globals->curtime)) ||
			!IsWritableMemory(&globals->tickcount, sizeof(globals->tickcount)) ||
			!IsWritableMemory(&globals->interpolationAmount, sizeof(globals->interpolationAmount)) ||
			!IsWritableMemory(reinterpret_cast<const void *>(saved.clientModuleBase + 0x010E71C8),
				sizeof(currentPacketTimestamp)))
		{
			error = "client global-time restore destinations are not writable";
			return false;
		}
		return true;
	}

	// Present the original packet's time context to PreDataUpdate/PostDataUpdate.
	// The regular render-time values are restored before the queued OnDataChanged
	// events are processed at the client render-start phase.
	void ApplyClientPacketTimeContext(const ClientGlobalTimeCheckpoint &saved)
	{
		auto *globals = reinterpret_cast<Scrub001EngineAbi::CGlobalVarsBaseProbeLayout *>(saved.globalVarsAddress);
		globals->curtime = saved.lastPacketTimestamp;
		globals->tickcount = saved.serverTick;
		globals->interpolationAmount = saved.renderInterpolationAmount;
		*reinterpret_cast<float *>(saved.clientModuleBase + 0x010E71C8) = saved.lastPacketTimestamp;
	}

	void RestoreClientRenderTimeContext(const ClientGlobalTimeCheckpoint &saved)
	{
		auto *globals = reinterpret_cast<Scrub001EngineAbi::CGlobalVarsBaseProbeLayout *>(saved.globalVarsAddress);
		globals->curtime = saved.renderCurtime;
		globals->tickcount = saved.renderTickcount;
		globals->interpolationAmount = saved.renderInterpolationAmount;
		*reinterpret_cast<float *>(saved.clientModuleBase + 0x010E71C8) = saved.lastPacketTimestamp;
	}

	struct Scrub001Checkpoint
	{
		bool valid = false;
		int demoTick = -1;
		int serverTick = -1;
		std::uintptr_t clientStateAddress = 0;
		std::uintptr_t managerAddress = 0;
		std::vector<CheckpointFrame> frames;
		std::vector<CheckpointEntity> entities;
		DemoCursorCheckpoint demoCursor;
		ClientNetworkStateCheckpoint clientNetworkState;
		ClientGlobalTimeCheckpoint clientGlobalTime;
		std::uint64_t entitySetFingerprint = 0;
		std::uint64_t stringTableFingerprint = 0;
		int stringTableCount = 0;
		std::size_t stringTableEntryCount = 0;
		std::size_t stringTableUserDataBytes = 0;
		std::size_t totalProperties = 0;
		int unsupportedProperties = 0;
	};

	std::string HashHex(std::uint64_t value)
	{
		std::ostringstream stream;
		stream << std::hex << std::setw(16) << std::setfill('0') << value;
		return stream.str();
	}

	std::string LiveFrameJson(const LiveFrameMetadata &frame, const EntityInventorySnapshot &entities)
	{
		std::ostringstream row;
		row << "{\"type\":\"live_client_frame\""
			<< ",\"demo_tick\":" << frame.demoTick
			<< ",\"server_tick\":" << frame.serverTick
			<< ",\"last_entity\":" << frame.lastEntity
			<< ",\"transmit_entity_count\":" << frame.transmitCount
			<< ",\"transmit_hash\":" << JsonQuote(HashHex(frame.transmitHash))
			<< ",\"manager_frame_count\":" << frame.managerCount
			<< ",\"retained_ticks\":[";
		for (std::size_t i = 0; i < frame.retainedTicks.size(); ++i)
		{
			if (i) row << ",";
			row << frame.retainedTicks[i];
		}
		row << "],\"entity_inventory\":{";
		row << "\"sampled\":" << (entities.sampled ? "true" : "false")
			<< ",\"available\":" << (entities.available ? "true" : "false")
			<< ",\"networkable_entities\":" << entities.networkableEntities
			<< ",\"observed_networkables\":" << entities.observedNetworkables
			<< ",\"dormant_entities\":" << entities.dormantEntities
			<< ",\"highest_entity_index\":" << entities.highestEntityIndex
			<< ",\"entities_with_data_table_base\":" << entities.entitiesWithDataTableBase
			<< ",\"serial_numbers_captured\":" << (entities.serialNumbersCaptured ? "true" : "false")
			<< ",\"identity_fingerprint\":" << JsonQuote(HashHex(entities.identityFingerprint))
			<< ",\"class_id_counts\":{";
		bool first = true;
		for (const auto &entry : entities.classIdCounts)
		{
			if (!first) row << ",";
			first = false;
			row << JsonQuote(std::to_string(entry.first)) << ":" << entry.second;
		}
		row << "},\"class_counts\":{";
		first = true;
		for (const auto &entry : entities.classCounts)
		{
			if (!first) row << ",";
			first = false;
			row << JsonQuote(entry.first) << ":" << entry.second;
		}
		row << "},\"networked_property_bytes_hashed\":false}}";
		return row.str();
	}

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
				ExpectedFrameMetadata expected;
				m_FrameHistory.Process(state, *packetEntities,
					[this](const std::string &frameRow) { RecordFrame(frameRow); }, &expected);
				if (expected.applied)
				{
					std::lock_guard<std::mutex> lock(m_Shared.expectedMutex);
					m_Shared.expectedFrames[FrameKey(expected.demoTick, expected.serverTick)] = std::move(expected);
				}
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
		void OnClientFrameStage()
		{
			if (!m_Active.load(std::memory_order_relaxed)) return;
			if (!m_EntityInventory.Ready())
			{
				const std::uint64_t now = GetTickCount64();
				if (now - m_LastEntityListResolveAttempt >= 2000)
				{
					m_LastEntityListResolveAttempt = now;
					m_EntityInventory.Initialize();
					if (m_EntityInventory.Ready())
					{
						std::lock_guard<std::mutex> lock(m_LiveMutex);
						if (m_LiveWriter) m_LiveWriter->Write("{\"type\":\"live_entity_list_ready\"}");
					}
				}
			}
			if (!m_FrameProbe.Ready())
			{
				const std::uint64_t now = GetTickCount64();
				if (now - m_LastResolveAttempt >= 2000)
				{
					m_LastResolveAttempt = now;
					std::string resolveError;
					const bool resolved = m_FrameProbe.Initialize(resolveError);
					std::lock_guard<std::mutex> lock(m_LiveMutex);
					if (m_LiveWriter)
					{
						if (resolved) m_LiveWriter->Write("{\"type\":\"live_probe_ready\"}");
						else if (resolveError != m_LastProbeError)
						{
							m_LiveWriter->Write("{\"type\":\"live_probe_error\",\"message\":" + JsonQuote(resolveError) + "}");
							m_LastProbeError = resolveError;
						}
					}
				}
				if (!m_FrameProbe.Ready()) return;
			}
			auto *demoInfo = g_VEngineClient ? g_VEngineClient->GetDemoInfoEx() : nullptr;
			if (!demoInfo) return;

			LiveFrameMetadata frame;
			std::string error;
			if (!m_FrameProbe.Capture(frame, error))
			{
				std::lock_guard<std::mutex> lock(m_LiveMutex);
				if (error != m_LastProbeError && m_LiveWriter)
				{
					m_LiveWriter->Write("{\"type\":\"live_probe_error\",\"message\":" + JsonQuote(error) + "}");
					m_LastProbeError = error;
				}
				return;
			}

			frame.demoTick = demoInfo->GetDemoPlaybackTick();
			if (frame.demoTick < 0 || frame.serverTick <= 0) return;
			std::lock_guard<std::mutex> lock(m_LiveMutex);
			// FRAME_NET_UPDATE_END is also reached on frames without a new
			// PacketEntities message. Only emit a sample when the live frame
			// manager tail or its metadata has actually changed.
			if (m_HasLastLiveKey && frame.lastFrameAddress == m_LastFrameAddress &&
				frame.serverTick == m_LastLiveServerTick && frame.managerCount == m_LastLiveManagerCount &&
				frame.lastEntity == m_LastLiveLastEntity && frame.transmitHash == m_LastLiveTransmitHash &&
				frame.retainedTicks == m_LastLiveRetainedTicks)
				return;
			// Entity-list inventory is intentionally sampled periodically; the
			// per-packet CClientFrame comparison remains continuous.
			EntityInventorySnapshot entities;
			const bool sampleInventory = m_LiveSamples.empty() || (m_LiveSamples.size() % 128 == 0);
			if (sampleInventory) entities = m_EntityInventory.Capture();
			if (m_LiveWriter) m_LiveWriter->Write(LiveFrameJson(frame, entities));
			m_LiveSamples.push_back(frame);
			m_HasLastLiveKey = true;
			m_LastFrameAddress = frame.lastFrameAddress;
			m_LastLiveServerTick = frame.serverTick;
			m_LastLiveManagerCount = frame.managerCount;
			m_LastLiveLastEntity = frame.lastEntity;
			m_LastLiveTransmitHash = frame.transmitHash;
			m_LastLiveRetainedTicks = frame.retainedTicks;
		}

		std::string BuildLiveComparisonSummary()
		{
			std::unordered_map<std::uint64_t, ExpectedFrameMetadata> expected;
			{
				std::lock_guard<std::mutex> lock(m_Shared.expectedMutex);
				expected = m_Shared.expectedFrames;
			}
			std::vector<LiveFrameMetadata> live;
			{
				std::lock_guard<std::mutex> lock(m_LiveMutex);
				live = m_LiveSamples;
			}

			std::uint64_t matched = 0, unmatchedLive = 0;
			std::uint64_t countMismatches = 0, lastEntityMismatches = 0;
			std::uint64_t hashMismatches = 0, windowMismatches = 0;
			for (const LiveFrameMetadata &sample : live)
			{
				auto it = expected.find(FrameKey(sample.demoTick, sample.serverTick));
				if (it == expected.end()) { ++unmatchedLive; continue; }
				++matched;
				const ExpectedFrameMetadata &reference = it->second;
				if (sample.transmitCount != reference.transmitCount) ++countMismatches;
				if (sample.lastEntity != reference.lastEntity) ++lastEntityMismatches;
				if (sample.transmitHash != reference.transmitHash) ++hashMismatches;
				if (sample.retainedTicks != reference.retainedTicks) ++windowMismatches;
			}
			const std::uint64_t unobservedExpected = expected.size() > matched ? expected.size() - matched : 0;
			const bool allMatch = !expected.empty() && matched == expected.size() &&
				unmatchedLive == 0 && countMismatches == 0 && lastEntityMismatches == 0 &&
				hashMismatches == 0 && windowMismatches == 0;

			std::ostringstream row;
			row << "{\"type\":\"live_comparison_summary\""
				<< ",\"parser_finished\":" << (m_ParserDone.load() ? "true" : "false")
				<< ",\"offline_expected_frames\":" << expected.size()
				<< ",\"live_samples\":" << live.size()
				<< ",\"matched\":" << matched
				<< ",\"unmatched_live_samples\":" << unmatchedLive
				<< ",\"offline_frames_not_observed_live\":" << unobservedExpected
				<< ",\"transmit_count_mismatches\":" << countMismatches
				<< ",\"last_entity_mismatches\":" << lastEntityMismatches
				<< ",\"transmit_hash_mismatches\":" << hashMismatches
				<< ",\"retained_window_mismatches\":" << windowMismatches
				<< ",\"all_frames_match\":" << (allMatch ? "true" : "false")
				<< ",\"key\":\"demo_tick+server_tick\"}";
			return row.str();
		}


		bool CaptureCheckpointCore(std::string &report)
		{
			std::string buildError;
			if (!ValidateScrub001TargetBuild(buildError))
			{
				report = "capture refused: " + buildError;
				return false;
			}
			WriteCheckpointStage("capture_build_guard_passed");
			if (!ValidateDataChangedQueueEmpty(buildError))
			{
				report = "capture refused: " + buildError;
				return false;
			}
			if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || !g_VEngineClient->IsPaused())
			{
				report = "capture requires a loaded demo that is paused";
				return false;
			}
			if (!m_FrameProbe.Ready())
			{
				std::string error;
				if (!m_FrameProbe.Initialize(error)) { report = "frame-manager probe: " + error; return false; }
			}
			if (!m_EntityInventory.Ready()) m_EntityInventory.Initialize();
			if (!m_EntityInventory.Ready()) { report = "VClientEntityList003 is unavailable"; return false; }
			if (!m_StringTableProbe.Ready())
			{
				std::string error;
				if (!m_StringTableProbe.Initialize(error)) { report = "string-table probe: " + error; return false; }
			}
			if (!m_DemoCursorProbe.Ready())
			{
				std::string error;
				if (!m_DemoCursorProbe.Initialize(error)) { report = "demo cursor probe: " + error; return false; }
			}

			Scrub001Checkpoint next;
			next.clientStateAddress = m_FrameProbe.ClientStateAddress();
			next.managerAddress = m_FrameProbe.ManagerAddress();
			if (!next.clientStateAddress || !next.managerAddress)
			{
				report = "validated client state/frame manager address is unavailable";
				return false;
			}

			LiveFrameMetadata liveFrame;
			std::string error;
			if (!m_FrameProbe.Capture(liveFrame, error))
			{
				report = "live frame capture: " + error;
				return false;
			}
			auto *demoInfo = g_VEngineClient ? g_VEngineClient->GetDemoInfoEx() : nullptr;
			if (!demoInfo)
			{
				report = "demo playback tick information became unavailable during capture";
				return false;
			}
			next.demoTick = demoInfo->GetDemoPlaybackTick();
			next.serverTick = liveFrame.serverTick;
			if (next.demoTick < 0)
			{
				report = "demo playback tick is invalid during checkpoint capture";
				return false;
			}
			if (!CaptureClientGlobalTime(next.clientGlobalTime, next.serverTick, error))
			{
				report = "client global-time capture: " + error;
				return false;
			}
			WriteCheckpointStage("capture_client_time_saved",
				"packet_time=" + std::to_string(next.clientGlobalTime.lastPacketTimestamp) +
				", render_time=" + std::to_string(next.clientGlobalTime.renderCurtime) +
				", render_tick=" + std::to_string(next.clientGlobalTime.renderTickcount));
			WriteCheckpointStage("capture_live_frame_saved", "demo_tick=" + std::to_string(next.demoTick) + ", server_tick=" + std::to_string(next.serverTick));
			StringTableFingerprint stringTables;
			if (!m_StringTableProbe.Capture(stringTables, error))
			{
				report = "string-table capture: " + error;
				return false;
			}
			next.stringTableFingerprint = stringTables.hash;
			next.stringTableCount = stringTables.tableCount;
			next.stringTableEntryCount = stringTables.entryCount;
			next.stringTableUserDataBytes = stringTables.userDataBytes;
			if (!ClientNetworkStateProbe::Capture(next.clientStateAddress, next.clientNetworkState, error))
			{
				report = "client network-state capture: " + error;
				return false;
			}
			if (!m_DemoCursorProbe.Capture(next.demoCursor, error))
			{
				report = "demo cursor capture: " + error;
				return false;
			}
			if (!CaptureFrameManagerState(next.managerAddress, next.frames, error))
			{
				report = "frame history capture: " + error;
				return false;
			}
			WriteCheckpointStage("capture_frame_history_saved", "frames=" + std::to_string(next.frames.size()));
			if (!CaptureEntityState(m_EntityInventory.EntityList(), next.entities, next.totalProperties,
				next.unsupportedProperties, error))
			{
				report = "entity state capture: " + error;
				return false;
			}
			WriteCheckpointStage("capture_entity_state_walked", "entities=" + std::to_string(next.entities.size()) + ", properties=" + std::to_string(next.totalProperties) + ", unsupported=" + std::to_string(next.unsupportedProperties));
			if (next.unsupportedProperties)
			{
				std::ostringstream message;
				message << "checkpoint not stored: " << next.unsupportedProperties
					<< " receive-table properties use unsupported types/layouts; refusing a partial checkpoint";
				report = message.str();
				return false;
			}

			next.entitySetFingerprint = EntitySetFingerprint(next.entities);
			next.valid = true;
			m_Checkpoint = std::move(next);
			WriteCheckpointStage("capture_checkpoint_stored", "demo_tick=" + std::to_string(m_Checkpoint.demoTick));

			std::ostringstream message;
			message << "checkpoint captured: demo tick " << m_Checkpoint.demoTick
				<< ", server tick " << m_Checkpoint.serverTick
				<< ", " << m_Checkpoint.entities.size() << " entities"
				<< ", " << m_Checkpoint.totalProperties << " network properties"
				<< ", " << m_Checkpoint.frames.size() << " retained client frames"
				<< ", string tables " << m_Checkpoint.stringTableCount
				<< "/" << m_Checkpoint.stringTableEntryCount << " entries"
				<< ", packet time " << m_Checkpoint.clientGlobalTime.lastPacketTimestamp
				<< ", demo file offset " << m_Checkpoint.demoCursor.readPosition;
			report = message.str();
			return true;
		}

		bool RestoreCheckpointCore(std::string &report)
		{
			std::string buildError;
			if (!ValidateScrub001TargetBuild(buildError))
			{
				report = "restore refused: " + buildError;
				return false;
			}
			WriteCheckpointStage("restore_build_guard_passed");
			StandardRecvProxySet restoreProxies;
			if (!ReadStandardRecvProxySet(restoreProxies, buildError))
			{
				report = "restore refused: client receive-proxy guard: " + buildError;
				return false;
			}
			if (!ValidateDataChangedQueueEmpty(buildError))
			{
				report = "restore refused: " + buildError;
				return false;
			}
			if (!m_Checkpoint.valid) { report = "no checkpoint is stored"; return false; }
			if (!g_VEngineClient || !g_VEngineClient->IsPlayingDemo() || !g_VEngineClient->IsPaused())
			{
				report = "restore requires the same loaded demo to be paused";
				return false;
			}
			if (!m_FrameProbe.Ready() || !m_EntityInventory.Ready() || !m_DemoCursorProbe.Ready() || !m_StringTableProbe.Ready())
			{
				report = "one or more checkpoint probes are no longer initialized";
				return false;
			}
			if (m_FrameProbe.ClientStateAddress() != m_Checkpoint.clientStateAddress ||
				m_FrameProbe.ManagerAddress() != m_Checkpoint.managerAddress)
			{
				report = "client-state/frame-manager identity changed since checkpoint capture";
				return false;
			}

			std::string error;
			if (!ValidateClientGlobalTimeRestore(m_Checkpoint.clientGlobalTime, error))
			{
				report = "restore preflight: client global-time context: " + error;
				return false;
			}
			StringTableFingerprint currentStringTables;
			if (!m_StringTableProbe.Capture(currentStringTables, error))
			{
				report = "restore preflight: string-table fingerprint failed: " + error;
				return false;
			}
			if (currentStringTables.hash != m_Checkpoint.stringTableFingerprint ||
				currentStringTables.tableCount != m_Checkpoint.stringTableCount ||
				currentStringTables.entryCount != m_Checkpoint.stringTableEntryCount ||
				currentStringTables.userDataBytes != m_Checkpoint.stringTableUserDataBytes)
			{
				report = "restore refused: client string-table contents changed since checkpoint capture";
				return false;
			}
			if (!ClientNetworkStateProbe::ValidateRestore(m_Checkpoint.clientStateAddress,
				m_Checkpoint.clientNetworkState, error))
			{
				report = "restore preflight: client network state: " + error;
				return false;
			}
			LiveFrameMetadata currentFrame;
			if (!m_FrameProbe.Capture(currentFrame, error))
			{
				report = "restore preflight: live frame validation failed: " + error;
				return false;
			}
			std::vector<std::uintptr_t> liveFrameNodes;
			if (!ValidateCurrentFrameNodes(m_Checkpoint.managerAddress, m_Checkpoint.frames.size(), liveFrameNodes, error))
			{
				report = "restore preflight: " + error;
				return false;
			}


			WriteCheckpointStage("restore_frame_and_network_preflight_passed");
			if (!m_DemoCursorProbe.ValidateRestore(m_Checkpoint.demoCursor, error))
			{
				report = "restore preflight: demo cursor: " + error;
				return false;
			}
			std::vector<CheckpointEntity> liveEntities;
			std::size_t livePropertyCount = 0;
			int liveUnsupported = 0;
			if (!CaptureEntityState(m_EntityInventory.EntityList(), liveEntities, livePropertyCount, liveUnsupported, error))
			{
				report = "restore preflight: current entity inventory failed: " + error;
				return false;
			}
			if (liveUnsupported)
			{
				report = "restore preflight: current receive tables contain unsupported properties";
				return false;
			}
			if (liveEntities.size() != m_Checkpoint.entities.size())
			{
				report = "restore refused: networkable entity count changed since checkpoint capture";
				return false;
			}

			std::unordered_map<int, CheckpointEntity *> currentByIndex;
			for (CheckpointEntity &entity : liveEntities) currentByIndex.emplace(entity.entityIndex, &entity);

			IClientEntityListProbe *list = m_EntityInventory.EntityList();
			std::vector<ResolvedEntityRestore> resolvedEntities;
			resolvedEntities.reserve(m_Checkpoint.entities.size());
			for (const CheckpointEntity &saved : m_Checkpoint.entities)
			{
				auto it = currentByIndex.find(saved.entityIndex);
				if (it == currentByIndex.end() || it->second->classId != saved.classId ||
					it->second->handle != saved.handle || it->second->recvTable != saved.recvTable ||
					it->second->dormant != saved.dormant)
				{
					report = "restore refused: entity identity or dormancy/PVS state changed for entity " +
						std::to_string(saved.entityIndex);
					return false;
				}

				IClientNetworkableProbe *networkable = list->GetClientNetworkable(saved.entityIndex);
				if (!networkable || networkable->GetClientClass() != saved.clientClass)
				{
					report = "restore refused: client class identity changed for entity " + std::to_string(saved.entityIndex);
					return false;
				}
				void *dataBase = networkable->GetDataTableBasePtr();
				if (!dataBase || !IsReadableMemory(dataBase, sizeof(void *)))
				{
					report = "restore refused: entity data-table base unavailable for entity " +
						std::to_string(saved.entityIndex);
					return false;
				}

				ResolvedEntityRestore resolved;
				resolved.entityIndex = saved.entityIndex;
				resolved.networkable = networkable;
				resolved.dataBase = static_cast<std::uint8_t *>(dataBase);
				resolved.properties.reserve(saved.properties.size());

				for (const CheckpointProperty &property : saved.properties)
				{
					std::uint8_t *tableBase = resolved.dataBase;
					for (const RecvProp *tableProp : property.tablePath)
					{
						DataTableRecvVarProxyFn proxy = tableProp ? tableProp->GetDataTableProxyFn() : nullptr;
						const int offset = tableProp ? tableProp->GetOffset() : -1;
						if (!tableProp || !proxy || offset < 0 || offset > (1 << 20) ||
							!IsReadableMemory(tableProp, sizeof(RecvProp)))
						{
							report = "restore refused: receive-table path is no longer valid for entity " +
								std::to_string(saved.entityIndex);
							return false;
						}

						void *childBase = nullptr;
						if (proxy == restoreProxies.staticDataTable)
						{
							if (!IsReadableMemory(tableBase + offset, sizeof(void *)))
							{
								report = "restore refused: static receive-table base is unreadable";
								return false;
							}
							proxy(tableProp, &childBase, tableBase + offset, saved.entityIndex);
						}
						else if (proxy == restoreProxies.indexedDataTable)
						{
							std::string resolverReason;
							if (!ResolveIndexedDataTableBase(tableProp, tableBase, offset,
								restoreProxies, childBase, resolverReason))
							{
								report = "restore refused: indexed receive-table resolver: " + resolverReason;
								return false;
							}
						}
						else
						{
							report = "restore refused: receive-table path contains an unverified resolver";
							return false;
						}
						if (!childBase || !IsWritableMemory(childBase, sizeof(void *)))
						{
							report = "restore refused: data-table resolver did not resolve a writable child base";
							return false;
						}
						tableBase = static_cast<std::uint8_t *>(childBase);
					}

					if (!property.prop || property.leafOffset < 0 || property.value.empty())
					{
						report = "restore refused: a receive-table destination is no longer writable";
						return false;
					}

					std::uint8_t *propertyOutput = nullptr;
					if (property.indexedLeafArray)
					{
						if (property.proxyFunction != restoreProxies.indexedLeafArray ||
							property.type != DPT_Int)
						{
							report = "restore refused: indexed leaf-array proxy identity or type changed";
							return false;
						}
						void *resolvedDestination = nullptr;
						std::string resolverReason;
						if (!ResolveIndexedLeafArrayDestination(property.prop, tableBase,
							restoreProxies, resolvedDestination, resolverReason))
						{
							report = "restore refused: indexed leaf-array destination: " + resolverReason;
							return false;
						}
						propertyOutput = static_cast<std::uint8_t *>(resolvedDestination);
					}
					else
					{
						propertyOutput = tableBase + property.leafOffset;
					}

					if (!IsWritableMemory(propertyOutput, property.value.size()))
					{
						report = "restore refused: a receive-table destination is no longer writable";
						return false;
					}
					if (property.storageSize == 0 || property.value.size() != property.storageSize ||
						property.prop->GetProxyFn() != property.proxyFunction)
					{
						report = "restore refused: receive-property storage size or proxy identity changed";
						return false;
					}
					ResolvedPropertyRestore target;
					target.tableBase = tableBase;
					target.output = propertyOutput;
					target.property = &property;
					if (std::memcmp(target.output, property.value.data(), property.storageSize) != 0)
						resolved.needsCallbacks = true;
					resolved.properties.push_back(target);
				}
				resolvedEntities.push_back(std::move(resolved));
			}

			WriteCheckpointStage("restore_all_destinations_resolved", "entities=" + std::to_string(resolvedEntities.size()));

			// Recheck immediately before the first mutation. Restore will create
			// OnDataChanged events via PreDataUpdate; do not mix them with unrelated
			// pending events from the advanced timeline.
			if (!ValidateDataChangedQueueEmpty(error))
			{
				report = "restore refused before commit: " + error;
				return false;
			}

			// All destinations, retained-frame nodes and the demo cursor passed preflight.
			// Rewind the file cursor/clock while playback is paused, before entity writes.
			WriteCheckpointStage("restore_commit_started", "saved_tick=" + std::to_string(m_Checkpoint.demoTick));
			if (!m_DemoCursorProbe.Restore(m_Checkpoint.demoCursor, error))
			{
				report = "restore refused before entity writes: demo cursor restore failed: " + error;
				return false;
			}
			WriteCheckpointStage("restore_demo_cursor_rewound", "read_position=" + std::to_string(m_Checkpoint.demoCursor.readPosition));
			ApplyClientPacketTimeContext(m_Checkpoint.clientGlobalTime);
			WriteCheckpointStage("restore_packet_time_context_applied",
				"server_tick=" + std::to_string(m_Checkpoint.clientGlobalTime.serverTick));
			std::size_t callbackEntities = 0;
			for (ResolvedEntityRestore &entity : resolvedEntities)
			{
				if (entity.needsCallbacks)
				{
					++callbackEntities;
					entity.networkable->PreDataUpdate(1); // DATA_UPDATE_DATATABLE_CHANGED
				}
			}
			WriteCheckpointStage("restore_pre_data_update_complete", "callback_entities=" + std::to_string(callbackEntities));

			for (ResolvedEntityRestore &entity : resolvedEntities)
			{
				for (const ResolvedPropertyRestore &target : entity.properties)
				{
					const CheckpointProperty &saved = *target.property;
					// Checkpoint bytes are the post-proxy storage representation.
					// Re-running a receive proxy would transform them a second time
					// (e.g. EHANDLE, model-index and minus-one proxies).
					std::memcpy(target.output, saved.value.data(), saved.storageSize);
				}
			}

			WriteCheckpointStage("restore_entity_bytes_written");
			for (ResolvedEntityRestore &entity : resolvedEntities)
			{
				if (entity.needsCallbacks)
				{
					// PreDataUpdate queues OnDataChanged for the client's normal
					// render-start phase; do not dispatch that event here.
					entity.networkable->PostDataUpdate(1);
				}
			}

			// Restore the checkpoint's paused/render-time globals before the client
			// drains PreDataUpdate's queued OnDataChanged callbacks at render start.
			RestoreClientRenderTimeContext(m_Checkpoint.clientGlobalTime);
			WriteCheckpointStage("restore_render_time_context_restored");

			// All frame nodes and write destinations were validated before the first mutation.
			// Commit is deliberately non-failing: returning an error here would leave a
			// half-restored client after entity callbacks have already run.
			WriteCheckpointStage("restore_post_data_update_complete", "callback_entities=" + std::to_string(callbackEntities));
			CommitFrameManagerState(m_Checkpoint.managerAddress, m_Checkpoint.frames, liveFrameNodes);
			WriteCheckpointStage("restore_frame_manager_committed");
			ClientNetworkStateProbe::RestoreScalars(m_Checkpoint.clientStateAddress,
				m_Checkpoint.clientNetworkState);
			WriteCheckpointStage("restore_client_scalars_committed");
			std::ostringstream message;
			message << "partial checkpoint applied: demo tick " << m_Checkpoint.demoTick
				<< ", server tick " << m_Checkpoint.serverTick
				<< ", " << resolvedEntities.size() << " entities"
				<< ", " << livePropertyCount << " receive properties preflighted"
				<< ", " << m_Checkpoint.frames.size() << " client frames"
				<< ", demo file offset " << m_Checkpoint.demoCursor.readPosition
				<< ". Packet callbacks used the saved time context; playback remains paused. "
				<< "Interpolation samples pruned before capture, prediction state, temporary effects "
				<< "and other derived client state are not fully restored.";
			report = message.str();
			return true;
		}

		void BeginCheckpointDiagnosticFile()
		{
			if (m_CheckpointDiagnosticFile.is_open()) m_CheckpointDiagnosticFile.close();
			char tempPath[MAX_PATH] = {};
			const DWORD length = GetTempPathA(MAX_PATH, tempPath);
			std::string directory;
			if (length > 0 && length < MAX_PATH) directory.assign(tempPath, length);
			std::ostringstream name;
			name << "scrub001_checkpoint_" << GetCurrentProcessId() << "_" << GetTickCount64() << ".jsonl";
			m_CheckpointDiagnosticPath = directory + name.str();
			m_CheckpointDiagnosticBytes = 0;
			m_CheckpointDiagnosticRowsSinceFlush = 0;
			m_CheckpointDiagnosticLimitReached = false;
			m_CheckpointDiagnosticFile.open(m_CheckpointDiagnosticPath.c_str(),
				std::ios::binary | std::ios::out | std::ios::trunc);
		}

		void WriteCheckpointDiagnostic(const std::string &row)
		{
			if (m_CheckpointDiagnosticPath.empty()) return;
			if (!m_CheckpointDiagnosticFile.is_open())
				m_CheckpointDiagnosticFile.open(m_CheckpointDiagnosticPath.c_str(),
					std::ios::binary | std::ios::out | std::ios::app);
			if (!m_CheckpointDiagnosticFile.good()) return;
			const std::string data = row + "\n";
			constexpr std::uint64_t kCheckpointDiagnosticLimit = 64ull * 1024ull * 1024ull;
			if (m_CheckpointDiagnosticBytes + data.size() > kCheckpointDiagnosticLimit)
			{
				if (!m_CheckpointDiagnosticLimitReached)
				{
					const std::string marker = "{\"type\":\"diagnostic_limit_reached\",\"limit_bytes\":67108864}\n";
					m_CheckpointDiagnosticFile.write(marker.data(), static_cast<std::streamsize>(marker.size()));
					m_CheckpointDiagnosticBytes += marker.size();
					m_CheckpointDiagnosticLimitReached = true;
				}
				m_CheckpointDiagnosticFile.flush();
				m_CheckpointDiagnosticRowsSinceFlush = 0;
				return;
			}
			m_CheckpointDiagnosticFile.write(data.data(), static_cast<std::streamsize>(data.size()));
			m_CheckpointDiagnosticBytes += data.size();
			if (++m_CheckpointDiagnosticRowsSinceFlush >= 128)
			{
				m_CheckpointDiagnosticFile.flush();
				m_CheckpointDiagnosticRowsSinceFlush = 0;
			}
		}

		void FlushCheckpointDiagnostic()
		{
			if (m_CheckpointDiagnosticFile.is_open())
			{
				m_CheckpointDiagnosticFile.flush();
				m_CheckpointDiagnosticRowsSinceFlush = 0;
			}
		}

		void WriteCheckpointStage(const char *stage, const std::string &details = std::string())
		{
			std::ostringstream row;
			row << "{\"type\":\"checkpoint_stage\",\"stage\":" << JsonQuote(stage)
				<< ",\"details\":" << JsonQuote(details);
			if (g_VEngineClient)
			{
				auto *demoInfo = g_VEngineClient->GetDemoInfoEx();
				if (demoInfo) row << ",\"demo_tick\":" << demoInfo->GetDemoPlaybackTick();
			}
			row << "}";
			WriteCheckpointDiagnostic(row.str());
			FlushCheckpointDiagnostic();
		}

		void WriteCheckpointDiagnosticResult(const char *action, bool ok, const std::string &report)
		{
			std::ostringstream row;
			row << "{\"type\":\"operation_result\",\"action\":" << JsonQuote(action)
				<< ",\"ok\":" << (ok ? "true" : "false")
				<< ",\"report\":" << JsonQuote(report) << "}";
			WriteCheckpointDiagnostic(row.str());
		}

		void RunCheckpointDiagnostics(const char *phase)
		{
			std::string buildError;
			const bool buildOk = ValidateScrub001TargetBuild(buildError);
			const bool playing = g_VEngineClient && g_VEngineClient->IsPlayingDemo();
			const bool paused = g_VEngineClient && g_VEngineClient->IsPaused();
			int demoTick = -1;
			int totalTicks = -1;
			if (g_VEngineClient)
			{
				if (auto *demoInfo = g_VEngineClient->GetDemoInfoEx())
				{
					demoTick = demoInfo->GetDemoPlaybackTick();
					totalTicks = demoInfo->GetDemoPlaybackTotalTicks();
				}
			}
			std::ostringstream run;
			run << "{\"type\":\"run\",\"phase\":" << JsonQuote(phase)
				<< ",\"build_guard_ok\":" << (buildOk ? "true" : "false")
				<< ",\"build_guard_error\":" << JsonQuote(buildError)
				<< ",\"playing_demo\":" << (playing ? "true" : "false")
				<< ",\"paused\":" << (paused ? "true" : "false")
				<< ",\"demo_tick\":" << demoTick
				<< ",\"total_demo_ticks\":" << totalTicks
				<< ",\"engine_base\":" << JsonQuote(CheckpointPointerString(
					reinterpret_cast<std::uintptr_t>(GetModuleHandleA("engine.dll"))))
				<< ",\"client_base\":" << JsonQuote(CheckpointPointerString(
					reinterpret_cast<std::uintptr_t>(GetModuleHandleA("client.dll"))))
				<< ",\"checkpoint_stored\":" << (m_Checkpoint.valid ? "true" : "false")
				<< ",\"checkpoint_tick\":" << (m_Checkpoint.valid ? m_Checkpoint.demoTick : -1)
				<< ",\"diagnostic_file\":" << JsonQuote(m_CheckpointDiagnosticPath) << "}";
			WriteCheckpointDiagnostic(run.str());

			if (buildOk)
			{
				DataChangedQueueDiagnostic queue;
				std::string queueError;
				const bool queueReadable = ReadDataChangedQueueDiagnostic(queue, queueError);
				std::ostringstream row;
				row << "{\"type\":\"data_changed_queue\",\"phase\":" << JsonQuote(phase)
					<< ",\"readable\":" << (queueReadable ? "true" : "false")
					<< ",\"address\":" << JsonQuote(CheckpointPointerString(queue.address));
				if (queueReadable)
					row << ",\"head\":" << queue.head << ",\"tail\":" << queue.tail
						<< ",\"count\":" << queue.count
						<< ",\"empty\":" << (queue.count == 0 && queue.head == 0xFFFFu && queue.tail == 0xFFFFu ? "true" : "false");
				else row << ",\"error\":" << JsonQuote(queueError);
				row << "}";
				WriteCheckpointDiagnostic(row.str());
			}

			if (!buildOk)
			{
				WriteCheckpointDiagnostic("{\"type\":\"diagnostic_summary\",\"phase\":" +
					JsonQuote(phase) + ",\"result\":\"target_build_guard_failed; runtime probes skipped\"}");
				return;
			}

			std::string initError;
			if (!m_FrameProbe.Ready() && !m_FrameProbe.Initialize(initError))
			{
				WriteCheckpointDiagnostic("{\"type\":\"component\",\"phase\":" + JsonQuote(phase) +
					",\"component\":\"frame_probe\",\"ok\":false,\"error\":" + JsonQuote(initError) + "}");
			}
			else
			{
				WriteCheckpointDiagnostic("{\"type\":\"component\",\"phase\":" + JsonQuote(phase) +
					",\"component\":\"frame_probe\",\"ok\":true,\"client_state\":" +
					JsonQuote(CheckpointPointerString(m_FrameProbe.ClientStateAddress())) +
					",\"frame_manager\":" + JsonQuote(CheckpointPointerString(m_FrameProbe.ManagerAddress())) + "}");
			}

			if (!m_EntityInventory.Ready()) m_EntityInventory.Initialize();
			WriteCheckpointDiagnostic("{\"type\":\"component\",\"phase\":" + JsonQuote(phase) +
				",\"component\":\"entity_list_probe\",\"ok\":" +
				(m_EntityInventory.Ready() ? "true" : "false") + "}");

			if (!m_StringTableProbe.Ready())
			{
				initError.clear();
				if (!m_StringTableProbe.Initialize(initError))
					WriteCheckpointDiagnostic("{\"type\":\"component\",\"phase\":" + JsonQuote(phase) +
						",\"component\":\"string_table_probe\",\"ok\":false,\"error\":" + JsonQuote(initError) + "}");
			}
			if (m_StringTableProbe.Ready())
			{
				StringTableFingerprint stringTables;
				std::string error;
				const bool ok = m_StringTableProbe.Capture(stringTables, error);
				std::ostringstream row;
				row << "{\"type\":\"component\",\"phase\":" << JsonQuote(phase)
					<< ",\"component\":\"string_tables\",\"ok\":" << (ok ? "true" : "false");
				if (ok)
					row << ",\"table_count\":" << stringTables.tableCount
						<< ",\"entry_count\":" << stringTables.entryCount
						<< ",\"user_data_bytes\":" << stringTables.userDataBytes
						<< ",\"fingerprint\":" << JsonQuote(HashHex(stringTables.hash));
				else row << ",\"error\":" << JsonQuote(error);
				row << "}";
				WriteCheckpointDiagnostic(row.str());
				if (ok && m_Checkpoint.valid)
				{
					WriteCheckpointDiagnostic("{\"type\":\"checkpoint_comparison\",\"phase\":" +
						JsonQuote(phase) + ",\"component\":\"string_tables\",\"same\":" +
						((stringTables.hash == m_Checkpoint.stringTableFingerprint &&
							stringTables.tableCount == m_Checkpoint.stringTableCount &&
							stringTables.entryCount == m_Checkpoint.stringTableEntryCount &&
							stringTables.userDataBytes == m_Checkpoint.stringTableUserDataBytes) ? "true" : "false") + "}");
				}
			}

			ClientNetworkStateCheckpoint networkState;
			bool networkStateOk = false;
			if (m_FrameProbe.Ready())
			{
				std::string error;
				networkStateOk = ClientNetworkStateProbe::Capture(
					m_FrameProbe.ClientStateAddress(), networkState, error);
				std::ostringstream row;
				row << "{\"type\":\"component\",\"phase\":" << JsonQuote(phase)
					<< ",\"component\":\"client_network_state\",\"ok\":"
					<< (networkStateOk ? "true" : "false");
				if (networkStateOk)
				{
					row << ",\"client_state\":" << JsonQuote(CheckpointPointerString(networkState.clientStateAddress))
						<< ",\"net_channel\":" << JsonQuote(CheckpointPointerString(networkState.netChannelAddress))
						<< ",\"current_sequence\":" << networkState.currentSequence
						<< ",\"net_out_sequence\":" << networkState.netOutSequence
						<< ",\"net_in_sequence\":" << networkState.netInSequence
						<< ",\"net_out_sequence_ack\":" << networkState.netOutSequenceAck
						<< ",\"delta_tick\":" << networkState.deltaTick
						<< ",\"paused\":" << (networkState.paused ? "true" : "false")
						<< ",\"paused_expire_time\":" << JsonFloat(networkState.pausedExpireTime)
						<< ",\"view_entity\":" << networkState.viewEntity
						<< ",\"server_count\":" << networkState.serverCount
						<< ",\"signon_state\":" << networkState.signonState
						<< ",\"max_clients\":" << networkState.maxClients
						<< ",\"player_slot\":" << networkState.playerSlot
						<< ",\"clock_drift_hex\":" << JsonQuote(CheckpointBytesHex(
							&networkState.clockDrift, sizeof(networkState.clockDrift)))
						<< ",\"baseline_count\":" << networkState.baselineCount
						<< ",\"baseline_bytes\":" << networkState.baselineBytes
						<< ",\"baseline_fingerprint\":" << JsonQuote(HashHex(networkState.baselineFingerprint))
						<< ",\"server_class_count\":" << networkState.serverClassCount
						<< ",\"server_class_bits\":" << networkState.serverClassBits
						<< ",\"server_class_array\":" << JsonQuote(CheckpointPointerString(networkState.serverClassArrayAddress))
						<< ",\"server_class_fingerprint\":" << JsonQuote(HashHex(networkState.serverClassFingerprint));
				}
				else row << ",\"error\":" << JsonQuote(error);
				row << "}";
				WriteCheckpointDiagnostic(row.str());
				if (networkStateOk && m_Checkpoint.valid)
				{
					const auto &saved = m_Checkpoint.clientNetworkState;
					std::ostringstream compare;
					compare << "{\"type\":\"checkpoint_comparison\",\"phase\":" << JsonQuote(phase)
						<< ",\"component\":\"client_network_state\""
						<< ",\"same_client_state\":" << (networkState.clientStateAddress == saved.clientStateAddress ? "true" : "false")
						<< ",\"same_net_channel\":" << (networkState.netChannelAddress == saved.netChannelAddress ? "true" : "false")
						<< ",\"current_sequence_changed\":" << (networkState.currentSequence != saved.currentSequence ? "true" : "false")
						<< ",\"net_out_sequence_changed\":" << (networkState.netOutSequence != saved.netOutSequence ? "true" : "false")
						<< ",\"net_in_sequence_changed\":" << (networkState.netInSequence != saved.netInSequence ? "true" : "false")
						<< ",\"net_out_sequence_ack_changed\":" << (networkState.netOutSequenceAck != saved.netOutSequenceAck ? "true" : "false")
						<< ",\"delta_tick_changed\":" << (networkState.deltaTick != saved.deltaTick ? "true" : "false")
						<< ",\"clock_drift_changed\":" << (std::memcmp(&networkState.clockDrift, &saved.clockDrift, sizeof(saved.clockDrift)) != 0 ? "true" : "false")
						<< ",\"baseline_fingerprint_same\":" << (networkState.baselineFingerprint == saved.baselineFingerprint ? "true" : "false")
						<< ",\"server_class_fingerprint_same\":" << (networkState.serverClassFingerprint == saved.serverClassFingerprint ? "true" : "false") << "}";
					WriteCheckpointDiagnostic(compare.str());
				}
			}

			DemoCursorCheckpoint cursor;
			bool cursorOk = false;
			if (!m_DemoCursorProbe.Ready())
			{
				initError.clear();
				if (!m_DemoCursorProbe.Initialize(initError))
					WriteCheckpointDiagnostic("{\"type\":\"component\",\"phase\":" + JsonQuote(phase) +
						",\"component\":\"demo_cursor_probe\",\"ok\":false,\"error\":" + JsonQuote(initError) + "}");
			}
			if (m_DemoCursorProbe.Ready())
			{
				std::string error;
				cursorOk = m_DemoCursorProbe.Capture(cursor, error);
				std::ostringstream row;
				row << "{\"type\":\"component\",\"phase\":" << JsonQuote(phase)
					<< ",\"component\":\"demo_cursor\",\"ok\":" << (cursorOk ? "true" : "false");
				if (cursorOk)
				{
					row << ",\"player\":" << JsonQuote(CheckpointPointerString(cursor.playerAddress))
						<< ",\"file\":" << JsonQuote(CheckpointPointerString(cursor.fileAddress))
						<< ",\"buffer\":" << JsonQuote(CheckpointPointerString(cursor.bufferAddress))
						<< ",\"stream_buffer\":" << (cursor.streamBuffer ? "true" : "false")
						<< ",\"file_name\":" << JsonQuote(cursor.fileName)
						<< ",\"read_position\":" << cursor.readPosition
						<< ",\"buffer_length\":" << cursor.bufferLength
						<< ",\"buffer_data\":" << JsonQuote(CheckpointPointerString(cursor.bufferDataAddress))
						<< ",\"buffer_allocation_count\":" << cursor.bufferAllocationCount
						<< ",\"buffer_grow_size\":" << cursor.bufferGrowSize
						<< ",\"buffer_put\":" << cursor.bufferPut
						<< ",\"buffer_error\":" << static_cast<unsigned>(cursor.bufferError)
						<< ",\"buffer_flags\":" << static_cast<unsigned>(cursor.bufferFlags)
						<< ",\"buffer_reserved\":" << static_cast<unsigned>(cursor.bufferReserved)
						<< ",\"buffer_tab\":" << cursor.bufferTab
						<< ",\"buffer_offset\":" << cursor.bufferOffset
						<< ",\"playback_tick\":" << cursor.playbackTick
						<< ",\"previous_tick\":" << cursor.previousTick
						<< ",\"skip_to_tick\":" << cursor.skipToTick
						<< ",\"end_tick\":" << cursor.endTick
						<< ",\"skip_packets_played\":" << cursor.skipPacketsPlayed
						<< ",\"auto_resume_time\":" << JsonFloat(cursor.autoResumeTime)
						<< ",\"playback_rate_modifier\":" << JsonFloat(cursor.playbackRateModifier)
						<< ",\"interpolate_view\":" << (cursor.interpolateView ? "true" : "false")
						<< ",\"reset_interpolation\":" << (cursor.resetInterpolation ? "true" : "false")
						<< ",\"destination_command_count\":" << cursor.destinationCommands.size()
						<< ",\"last_command_info_hex\":" << JsonQuote(CheckpointBytesHex(
							&cursor.lastCmdInfo, sizeof(cursor.lastCmdInfo)));
				}
				else row << ",\"error\":" << JsonQuote(error);
				row << "}";
				WriteCheckpointDiagnostic(row.str());
				if (cursorOk && m_Checkpoint.valid)
				{
					const auto &saved = m_Checkpoint.demoCursor;
					std::ostringstream compare;
					compare << "{\"type\":\"checkpoint_comparison\",\"phase\":" << JsonQuote(phase)
						<< ",\"component\":\"demo_cursor\""
						<< ",\"same_player\":" << (cursor.playerAddress == saved.playerAddress ? "true" : "false")
						<< ",\"same_file\":" << (cursor.fileAddress == saved.fileAddress ? "true" : "false")
						<< ",\"same_buffer\":" << (cursor.bufferAddress == saved.bufferAddress ? "true" : "false")
						<< ",\"same_buffer_data\":" << (cursor.bufferDataAddress == saved.bufferDataAddress ? "true" : "false")
						<< ",\"read_position_delta\":" << (cursor.readPosition - saved.readPosition)
						<< ",\"playback_tick_delta\":" << (cursor.playbackTick - saved.playbackTick)
						<< ",\"previous_tick_delta\":" << (cursor.previousTick - saved.previousTick)
						<< ",\"queue_count_delta\":" << (static_cast<long long>(cursor.destinationCommands.size()) -
							static_cast<long long>(saved.destinationCommands.size())) << "}";
					WriteCheckpointDiagnostic(compare.str());
				}
			}

			LiveFrameMetadata liveFrame;
			bool liveFrameOk = false;
			if (m_FrameProbe.Ready())
			{
				std::string error;
				liveFrameOk = m_FrameProbe.Capture(liveFrame, error);
				std::ostringstream row;
				row << "{\"type\":\"component\",\"phase\":" << JsonQuote(phase)
					<< ",\"component\":\"live_frame\",\"ok\":" << (liveFrameOk ? "true" : "false");
				if (liveFrameOk)
				{
					row << ",\"demo_tick\":" << liveFrame.demoTick
						<< ",\"server_tick\":" << liveFrame.serverTick
						<< ",\"frame_manager_count\":" << liveFrame.managerCount
						<< ",\"last_frame\":" << JsonQuote(CheckpointPointerString(liveFrame.lastFrameAddress))
						<< ",\"last_entity\":" << liveFrame.lastEntity
						<< ",\"transmit_count\":" << liveFrame.transmitCount
						<< ",\"transmit_hash\":" << JsonQuote(HashHex(liveFrame.transmitHash))
						<< ",\"retained_ticks\":[";
					for (std::size_t i = 0; i < liveFrame.retainedTicks.size(); ++i)
					{
						if (i) row << ",";
						row << liveFrame.retainedTicks[i];
					}
					row << "]";
				}
				else row << ",\"error\":" << JsonQuote(error);
				row << "}";
				WriteCheckpointDiagnostic(row.str());
			}

			if (m_FrameProbe.Ready())
			{
				CheckpointFrameManagerDiagnostic frameManager;
				const bool frameHeaderOk = DiagnoseCheckpointFrameManager(m_FrameProbe.ManagerAddress(), frameManager);
				std::ostringstream managerRow;
				managerRow << "{\"type\":\"frame_manager\",\"phase\":" << JsonQuote(phase)
					<< ",\"ok\":" << (frameHeaderOk ? "true" : "false")
					<< ",\"manager\":" << JsonQuote(CheckpointPointerString(frameManager.manager))
					<< ",\"vtable\":" << JsonQuote(CheckpointPointerString(frameManager.vtable))
					<< ",\"head\":" << JsonQuote(CheckpointPointerString(frameManager.head))
					<< ",\"tail\":" << JsonQuote(CheckpointPointerString(frameManager.tail))
					<< ",\"count\":" << frameManager.count
					<< ",\"list_consistent\":" << (frameManager.listConsistent ? "true" : "false")
					<< ",\"manager_writable\":" << (frameManager.managerWritable ? "true" : "false")
					<< ",\"error\":" << JsonQuote(frameManager.error) << "}";
				WriteCheckpointDiagnostic(managerRow.str());
				for (const CheckpointFrameDiagnostic &frame : frameManager.frames)
				{
					std::ostringstream row;
					row << "{\"type\":\"frame\",\"phase\":" << JsonQuote(phase)
						<< ",\"index\":" << frame.index
						<< ",\"address\":" << JsonQuote(CheckpointPointerString(frame.address))
						<< ",\"vtable\":" << JsonQuote(CheckpointPointerString(frame.vtable))
						<< ",\"tick\":" << frame.tick
						<< ",\"last_entity\":" << frame.lastEntity
						<< ",\"from_baseline\":" << JsonQuote(CheckpointPointerString(frame.fromBaseline))
						<< ",\"transmit_always\":" << JsonQuote(CheckpointPointerString(frame.transmitAlways))
						<< ",\"snapshot\":" << JsonQuote(CheckpointPointerString(frame.snapshot))
						<< ",\"next\":" << JsonQuote(CheckpointPointerString(frame.next))
						<< ",\"transmit_bits_readable\":" << (frame.transmitBitsReadable ? "true" : "false")
						<< ",\"transmit_hash\":" << JsonQuote(HashHex(frame.transmitHash))
						<< ",\"transmit_bits_hex\":" << JsonQuote(CheckpointBytesHex(frame.transmitBits.data(), frame.transmitBits.size()))
						<< ",\"transmit_bit_count\":" << frame.transmitBitCount
						<< ",\"writable\":" << (frame.writable ? "true" : "false") << "}";
					WriteCheckpointDiagnostic(row.str());
				}
				if (m_Checkpoint.valid)
				{
					std::size_t changedFrames = 0;
					for (std::size_t i = 0; i < m_Checkpoint.frames.size(); ++i)
					{
						const CheckpointFrame &saved = m_Checkpoint.frames[i];
						if (i >= frameManager.frames.size()) { ++changedFrames; continue; }
						const auto &current = frameManager.frames[i];
						const std::uint64_t savedHash = HashCheckpointBytes(
							14695981039346656037ull, saved.transmitBits.data(), saved.transmitBits.size());
						if (saved.tick != current.tick || saved.lastEntity != current.lastEntity ||
							savedHash != current.transmitHash) ++changedFrames;
					}
					std::ostringstream compare;
					compare << "{\"type\":\"checkpoint_comparison\",\"phase\":" << JsonQuote(phase)
						<< ",\"component\":\"frame_manager\""
						<< ",\"saved_frame_count\":" << m_Checkpoint.frames.size()
						<< ",\"current_frame_count\":" << frameManager.frames.size()
						<< ",\"changed_or_missing_frames\":" << changedFrames;
					if (!liveFrameOk) compare << ",\"live_frame_capture_failed\":true";
					compare << "}";
					WriteCheckpointDiagnostic(compare.str());
				}
			}

			std::vector<CheckpointEntity> entities;
			std::size_t propertyCount = 0;
			int unsupportedCount = 0;
			bool entitiesOk = false;
			std::string entityError;
			if (m_EntityInventory.Ready())
			{
				entitiesOk = CaptureEntityState(m_EntityInventory.EntityList(), entities,
					propertyCount, unsupportedCount, entityError);
				std::ostringstream component;
				component << "{\"type\":\"component\",\"phase\":" << JsonQuote(phase)
					<< ",\"component\":\"entity_state\",\"ok\":" << (entitiesOk ? "true" : "false")
					<< ",\"entity_count\":" << entities.size()
					<< ",\"supported_property_count\":" << propertyCount
					<< ",\"unsupported_property_count\":" << unsupportedCount
					<< ",\"error\":" << JsonQuote(entityError) << "}";
				WriteCheckpointDiagnostic(component.str());
				for (const CheckpointEntity &entity : entities)
				{
					std::ostringstream row;
					row << "{\"type\":\"entity\",\"phase\":" << JsonQuote(phase)
						<< ",\"entity_index\":" << entity.entityIndex
						<< ",\"class_id\":" << entity.classId
						<< ",\"class_name\":" << JsonQuote(entity.className)
						<< ",\"handle\":" << JsonQuote(CheckpointPointerString(entity.handle))
						<< ",\"networkable\":" << JsonQuote(CheckpointPointerString(entity.networkableAddress))
						<< ",\"data_base\":" << JsonQuote(CheckpointPointerString(entity.dataBaseAddress))
						<< ",\"dormant\":" << (entity.dormant ? "true" : "false")
						<< ",\"recv_table\":" << JsonQuote(CheckpointPointerString(
							reinterpret_cast<std::uintptr_t>(entity.recvTable)))
						<< ",\"fingerprint\":" << JsonQuote(HashHex(entity.fingerprint))
						<< ",\"property_count\":" << entity.properties.size()
						<< ",\"unsupported_property_count\":" << entity.unsupportedProperties
						<< ",\"unsupported_detail_count\":" << entity.unsupportedDetails.size()
						<< ",\"unsupported_details_omitted\":"
						<< (entity.unsupportedProperties > static_cast<int>(entity.unsupportedDetails.size()) ?
							entity.unsupportedProperties - static_cast<int>(entity.unsupportedDetails.size()) : 0)
						<< "}";
					WriteCheckpointDiagnostic(row.str());
					for (const CheckpointProperty &property : entity.properties)
					{
						std::ostringstream propertyRow;
						propertyRow << "{\"type\":\"property\",\"phase\":" << JsonQuote(phase)
							<< ",\"entity_index\":" << entity.entityIndex
							<< ",\"class_name\":" << JsonQuote(entity.className)
							<< ",\"path\":" << JsonQuote(CheckpointRecvPropertyPath(
								property.tablePath, property.prop, property.elementIndex))
							<< ",\"recv_type\":" << property.type
							<< ",\"offset\":" << property.leafOffset
							<< ",\"element_index\":" << property.elementIndex
							<< ",\"storage_size\":" << property.storageSize
							<< ",\"proxy\":" << JsonQuote(CheckpointPointerString(
								reinterpret_cast<std::uintptr_t>(property.proxyFunction)))
							<< ",\"value_hex\":" << JsonQuote(CheckpointBytesHex(
								property.value.data(), property.value.size())) << "}";
						WriteCheckpointDiagnostic(propertyRow.str());
					}
					for (const CheckpointUnsupportedProperty &detail : entity.unsupportedDetails)
					{
						std::ostringstream unsupportedRow;
						unsupportedRow << "{\"type\":\"unsupported_property\",\"phase\":" << JsonQuote(phase)
							<< ",\"entity_index\":" << entity.entityIndex
							<< ",\"class_name\":" << JsonQuote(entity.className)
							<< ",\"path\":" << JsonQuote(detail.path)
							<< ",\"recv_type\":" << detail.type
							<< ",\"offset\":" << detail.offset
							<< ",\"element_index\":" << detail.elementIndex
							<< ",\"proxy\":" << JsonQuote(CheckpointPointerString(detail.proxyFunction))
							<< ",\"reason\":" << JsonQuote(detail.reason) << "}";
						WriteCheckpointDiagnostic(unsupportedRow.str());
					}
				}
			}
			else
				WriteCheckpointDiagnostic("{\"type\":\"component\",\"phase\":" + JsonQuote(phase) +
					",\"component\":\"entity_state\",\"ok\":false,\"error\":\"entity-list probe unavailable\"}");

			if (m_Checkpoint.valid)
			{
				std::size_t changedProperties = 0;
				std::size_t missingProperties = 0;
				std::size_t changedEntities = 0;
				std::size_t callbackEntities = 0;
				std::unordered_map<int, const CheckpointEntity *> currentByIndex;
				for (const auto &entity : entities) currentByIndex.emplace(entity.entityIndex, &entity);
				for (const CheckpointEntity &savedEntity : m_Checkpoint.entities)
				{
					auto currentEntity = currentByIndex.find(savedEntity.entityIndex);
					if (currentEntity == currentByIndex.end())
					{
						++changedEntities;
						WriteCheckpointDiagnostic("{\"type\":\"entity_delta\",\"phase\":" + JsonQuote(phase) +
							",\"entity_index\":" + std::to_string(savedEntity.entityIndex) +
							",\"status\":\"missing\"}");
						continue;
					}
					const CheckpointEntity &now = *currentEntity->second;
					if (now.networkableAddress != savedEntity.networkableAddress || now.dataBaseAddress != savedEntity.dataBaseAddress)
					{
						std::ostringstream memoryDelta;
						memoryDelta << "{\"type\":\"entity_memory_delta\",\"phase\":" << JsonQuote(phase)
							<< ",\"entity_index\":" << savedEntity.entityIndex
							<< ",\"saved_networkable\":" << JsonQuote(CheckpointPointerString(savedEntity.networkableAddress))
							<< ",\"current_networkable\":" << JsonQuote(CheckpointPointerString(now.networkableAddress))
							<< ",\"saved_data_base\":" << JsonQuote(CheckpointPointerString(savedEntity.dataBaseAddress))
							<< ",\"current_data_base\":" << JsonQuote(CheckpointPointerString(now.dataBaseAddress)) << "}";
						WriteCheckpointDiagnostic(memoryDelta.str());
					}
					std::size_t entityChangedProperties = 0;
					if (now.classId != savedEntity.classId || now.handle != savedEntity.handle ||
						now.dormant != savedEntity.dormant || now.recvTable != savedEntity.recvTable)
					{
						++changedEntities;
						std::ostringstream row;
						row << "{\"type\":\"entity_delta\",\"phase\":" << JsonQuote(phase)
							<< ",\"entity_index\":" << savedEntity.entityIndex
							<< ",\"saved_class\":" << JsonQuote(savedEntity.className)
							<< ",\"current_class\":" << JsonQuote(now.className)
							<< ",\"saved_handle\":" << JsonQuote(CheckpointPointerString(savedEntity.handle))
							<< ",\"current_handle\":" << JsonQuote(CheckpointPointerString(now.handle))
							<< ",\"saved_dormant\":" << (savedEntity.dormant ? "true" : "false")
							<< ",\"current_dormant\":" << (now.dormant ? "true" : "false") << "}";
						WriteCheckpointDiagnostic(row.str());
					}
					for (const CheckpointProperty &savedProperty : savedEntity.properties)
					{
						auto currentProperty = std::find_if(now.properties.begin(), now.properties.end(),
							[&savedProperty](const CheckpointProperty &candidate)
							{
								return candidate.prop == savedProperty.prop &&
									candidate.elementIndex == savedProperty.elementIndex &&
									candidate.leafOffset == savedProperty.leafOffset;
							});
						if (currentProperty == now.properties.end())
						{
							++missingProperties;
							continue;
						}
						if (savedProperty.value.size() != currentProperty->value.size() ||
							std::memcmp(savedProperty.value.data(), currentProperty->value.data(),
								(std::min)(savedProperty.value.size(), currentProperty->value.size())) != 0)
						{
							++changedProperties;
							++entityChangedProperties;
							std::ostringstream row;
							row << "{\"type\":\"property_delta\",\"phase\":" << JsonQuote(phase)
								<< ",\"entity_index\":" << savedEntity.entityIndex
								<< ",\"class_name\":" << JsonQuote(savedEntity.className)
								<< ",\"path\":" << JsonQuote(CheckpointRecvPropertyPath(
									savedProperty.tablePath, savedProperty.prop, savedProperty.elementIndex))
								<< ",\"saved_hex\":" << JsonQuote(CheckpointBytesHex(
									savedProperty.value.data(), savedProperty.value.size()))
								<< ",\"current_hex\":" << JsonQuote(CheckpointBytesHex(
									currentProperty->value.data(), currentProperty->value.size())) << "}";
							WriteCheckpointDiagnostic(row.str());
						}
					}
					const bool needsCallbacks = entityChangedProperties != 0;
					if (needsCallbacks) ++callbackEntities;
					std::ostringstream callbackPlan;
					callbackPlan << "{\"type\":\"entity_callback_plan\",\"phase\":" << JsonQuote(phase)
						<< ",\"entity_index\":" << savedEntity.entityIndex
						<< ",\"class_name\":" << JsonQuote(savedEntity.className)
						<< ",\"changed_properties\":" << entityChangedProperties
						<< ",\"needs_callbacks\":" << (needsCallbacks ? "true" : "false") << "}";
					WriteCheckpointDiagnostic(callbackPlan.str());
				}
				std::ostringstream compare;
				compare << "{\"type\":\"checkpoint_comparison\",\"phase\":" << JsonQuote(phase)
					<< ",\"component\":\"entities\""
					<< ",\"saved_entity_count\":" << m_Checkpoint.entities.size()
					<< ",\"current_entity_count\":" << entities.size()
					<< ",\"changed_entities\":" << changedEntities
					<< ",\"changed_properties\":" << changedProperties
					<< ",\"entities_needing_callbacks\":" << callbackEntities
					<< ",\"missing_saved_properties\":" << missingProperties
					<< ",\"saved_entity_fingerprint\":" << JsonQuote(HashHex(m_Checkpoint.entitySetFingerprint))
					<< ",\"current_entity_fingerprint\":" << JsonQuote(HashHex(EntitySetFingerprint(entities))) << "}";
				WriteCheckpointDiagnostic(compare.str());
			}

			std::ostringstream summary;
			summary << "{\"type\":\"diagnostic_summary\",\"phase\":" << JsonQuote(phase)
				<< ",\"build_guard_ok\":" << (buildOk ? "true" : "false")
				<< ",\"frame_probe_ready\":" << (m_FrameProbe.Ready() ? "true" : "false")
				<< ",\"entity_probe_ready\":" << (m_EntityInventory.Ready() ? "true" : "false")
				<< ",\"entity_capture_ok\":" << (entitiesOk ? "true" : "false")
				<< ",\"entity_count\":" << entities.size()
				<< ",\"supported_properties\":" << propertyCount
				<< ",\"unsupported_properties\":" << unsupportedCount
				<< ",\"network_state_ok\":" << (networkStateOk ? "true" : "false")
				<< ",\"demo_cursor_ok\":" << (cursorOk ? "true" : "false")
				<< ",\"live_frame_ok\":" << (liveFrameOk ? "true" : "false") << "}";
			WriteCheckpointDiagnostic(summary.str());
		}

		bool CaptureCheckpoint(std::string &report)
		{
			BeginCheckpointDiagnosticFile();
			RunCheckpointDiagnostics("capture_before");
			// A failed new capture must not leave an older checkpoint silently restorable.
			m_Checkpoint = Scrub001Checkpoint{};
			const bool ok = CaptureCheckpointCore(report);
			WriteCheckpointDiagnosticResult("capture", ok, report);
			FlushCheckpointDiagnostic();
			if (ok) RunCheckpointDiagnostics("capture_after");
			if (!m_CheckpointDiagnosticPath.empty())
				report += " | diagnostics: " + m_CheckpointDiagnosticPath;
			return ok;
		}

		bool RestoreCheckpoint(std::string &report)
		{
			if (m_CheckpointDiagnosticPath.empty()) BeginCheckpointDiagnosticFile();
			RunCheckpointDiagnostics("restore_before");
			const bool ok = RestoreCheckpointCore(report);
			WriteCheckpointDiagnosticResult("restore", ok, report);
			FlushCheckpointDiagnostic();
			if (ok) RunCheckpointDiagnostics("restore_after");
			if (!m_CheckpointDiagnosticPath.empty())
				report += " | diagnostics: " + m_CheckpointDiagnosticPath;
			return ok;
		}

		std::string CheckpointStatus() const
		{
			if (!m_Checkpoint.valid) return "no checkpoint stored";
			std::ostringstream message;
			message << "checkpoint: demo tick " << m_Checkpoint.demoTick
				<< ", server tick " << m_Checkpoint.serverTick
				<< ", netchannel sequences out/in/ack "
				<< m_Checkpoint.clientNetworkState.netOutSequence << "/"
				<< m_Checkpoint.clientNetworkState.netInSequence << "/"
				<< m_Checkpoint.clientNetworkState.netOutSequenceAck
				<< ", entities " << m_Checkpoint.entities.size()
				<< ", network properties " << m_Checkpoint.totalProperties
				<< ", frames " << m_Checkpoint.frames.size()
				<< ", baselines " << m_Checkpoint.clientNetworkState.baselineCount
				<< ", server classes " << m_Checkpoint.clientNetworkState.serverClassCount
				<< ", file offset " << m_Checkpoint.demoCursor.readPosition
				<< ", diagnostics " << (m_CheckpointDiagnosticPath.empty() ? "not written" : m_CheckpointDiagnosticPath);
			return message.str();
		}

		void ClearCheckpoint() { m_Checkpoint = Scrub001Checkpoint{}; }

		struct ResolvedPropertyRestore
		{
			std::uint8_t *tableBase = nullptr;
			std::uint8_t *output = nullptr;
			const CheckpointProperty *property = nullptr;
		};

		struct ResolvedEntityRestore
		{
			int entityIndex = -1;
			IClientNetworkableProbe *networkable = nullptr;
			std::uint8_t *dataBase = nullptr;
			bool needsCallbacks = false;
			std::vector<ResolvedPropertyRestore> properties;
		};

		static bool CaptureEntityState(IClientEntityListProbe *list, std::vector<CheckpointEntity> &entities,
			std::size_t &propertyCount, int &unsupported, std::string &error)
		{
			entities.clear();
			propertyCount = 0;
			unsupported = 0;
			if (!list) { error = "entity-list interface is null"; return false; }
			StandardRecvProxySet standardProxies;
			if (!ReadStandardRecvProxySet(standardProxies, error))
				return false;
			const int highest = list->GetHighestEntityIndex();
			if (highest < 0 || highest >= 2048) { error = "entity-list highest index is outside TF2 limits"; return false; }

			for (int index = 0; index <= highest; ++index)
			{
				IClientNetworkableProbe *networkable = list->GetClientNetworkable(index);
				if (!networkable) continue;
				if (!IsReadableMemory(networkable, sizeof(void *)))
				{
					error = "client networkable pointer is unreadable";
					return false;
				}
				ClientClassProbe *clientClass = networkable->GetClientClass();
				if (!clientClass || !IsReadableMemory(clientClass, sizeof(ClientClassProbe)))
				{
					error = "client class descriptor is unavailable for entity " + std::to_string(index);
					return false;
				}
				void *unknown = networkable->GetIClientUnknown();
				if (!ValidateHandleInterface(unknown, error))
				{
					error = "entity " + std::to_string(index) + ": " + error;
					return false;
				}
				const std::uintptr_t handle = reinterpret_cast<IHandleEntityProbe *>(unknown)->GetRefEHandle();
				// CBaseHandle's INVALID_EHANDLE_INDEX is 0xFFFFFFFF even in
				// 64-bit builds; it is not necessarily uintptr_t(-1).
				if (handle == static_cast<std::uintptr_t>(0xFFFFFFFFu) ||
					handle == (std::numeric_limits<std::uintptr_t>::max)())
				{
					error = "entity " + std::to_string(index) + " has an invalid reference handle";
					return false;
				}

				void *base = networkable->GetDataTableBasePtr();
				RecvTable *recvTable = static_cast<RecvTable *>(clientClass->recvTable);
				if (!base || !recvTable || !IsReadableMemory(base, sizeof(void *)) ||
					!IsReadableMemory(recvTable, sizeof(RecvTable)))
				{
					error = "entity " + std::to_string(index) + " has no readable receive-table base";
					return false;
				}

				CheckpointEntity entity;
				entity.entityIndex = index;
				entity.classId = clientClass->classId;
				entity.handle = handle;
				entity.networkableAddress = reinterpret_cast<std::uintptr_t>(networkable);
				entity.dataBaseAddress = reinterpret_cast<std::uintptr_t>(base);
				entity.dormant = networkable->IsDormant();
				if (!ReadSmallCString(clientClass->networkName, entity.className, 256))
					entity.className = "<unreadable-class-name>";
				entity.clientClass = clientClass;
				entity.recvTable = recvTable;
				std::vector<const RecvProp *> tablePath;
				std::set<const RecvTable *> activeTables;
				if (!WalkRecvTable(recvTable, static_cast<std::uint8_t *>(base), index,
					tablePath, activeTables, standardProxies, entity, error))
					return false;
				propertyCount += entity.properties.size();
				unsupported += entity.unsupportedProperties;
				entities.push_back(std::move(entity));
			}
			if (entities.empty()) { error = "no networkable client entities were found"; return false; }
			return true;
		}

		static bool CaptureFrameManagerState(std::uintptr_t manager, std::vector<CheckpointFrame> &frames,
			std::string &error)
		{
			frames.clear();
			const std::size_t pointerSize = sizeof(void *);
			std::uintptr_t head = 0, tail = 0;
			int count = -1;
			if (!SafeRead(manager + pointerSize, head) || !SafeRead(manager + 2 * pointerSize, tail) ||
				!SafeRead(manager + 3 * pointerSize, count) || count <= 0 || count > 128 || !head || !tail)
			{
				error = "frame manager is empty or its header is invalid";
				return false;
			}
			const std::size_t bitsOffset = pointerSize + 8;
			const std::size_t fromBaselineOffset = bitsOffset + 256;
			const std::size_t transmitAlwaysOffset = fromBaselineOffset + pointerSize;
			const std::size_t nextOffset = transmitAlwaysOffset + pointerSize;
			const std::size_t snapshotOffset = nextOffset + pointerSize;
			std::uintptr_t current = head, last = 0, frameVtable = 0;
			for (int i = 0; i < count; ++i)
			{
				if (!IsReadableMemory(reinterpret_cast<const void *>(current), snapshotOffset + pointerSize))
				{
					error = "a retained client-frame object is unreadable";
					return false;
				}
				std::uintptr_t vtable = 0, fromBaseline = 0, transmitAlways = 0, next = 0, snapshot = 0;
				CheckpointFrame frame;
				if (!SafeRead(current, vtable) || !SafeRead(current + pointerSize, frame.lastEntity) ||
					!SafeRead(current + pointerSize + 4, frame.tick) ||
					!SafeRead(current + fromBaselineOffset, fromBaseline) ||
					!SafeRead(current + transmitAlwaysOffset, transmitAlways) ||
					!SafeRead(current + nextOffset, next) || !SafeRead(current + snapshotOffset, snapshot))
				{
					error = "a retained client-frame field is unreadable";
					return false;
				}
				if (i == 0) frameVtable = vtable;
				if (!vtable || vtable != frameVtable || frame.tick <= 0 ||
					frame.lastEntity < 0 || frame.lastEntity >= 2048 || fromBaseline || transmitAlways || snapshot)
				{
					error = "retained frame has unexpected vtable or pointer-owned state; refusing shallow restore";
					return false;
				}
				if (!IsReadableMemory(reinterpret_cast<const void *>(current + bitsOffset), frame.transmitBits.size()))
				{
					error = "retained frame transmit bitmap is unreadable";
					return false;
				}
				std::memcpy(frame.transmitBits.data(), reinterpret_cast<const void *>(current + bitsOffset), frame.transmitBits.size());
				frames.push_back(frame);
				last = current;
				current = next;
				if (i + 1 < count && !current)
				{
					error = "retained frame list ended before manager count";
					return false;
				}
			}
			if (last != tail || current)
			{
				error = "retained frame list length/tail disagrees with manager header";
				return false;
			}
			return true;
		}

		static bool ValidateCurrentFrameNodes(std::uintptr_t manager, std::size_t expectedCount,
			std::vector<std::uintptr_t> &nodes, std::string &error)
		{
			nodes.clear();
			const std::size_t pointerSize = sizeof(void *);
			std::uintptr_t head = 0, tail = 0;
			int count = -1;
			if (!SafeRead(manager + pointerSize, head) || !SafeRead(manager + 2 * pointerSize, tail) ||
				!SafeRead(manager + 3 * pointerSize, count) || count <= 0 || count > 128 ||
				static_cast<std::size_t>(count) != expectedCount || !head || !tail)
			{
				error = "current retained-frame count differs from checkpoint";
				return false;
			}
			const std::size_t bitsOffset = pointerSize + 8;
			const std::size_t fromBaselineOffset = bitsOffset + 256;
			const std::size_t transmitAlwaysOffset = fromBaselineOffset + pointerSize;
			const std::size_t nextOffset = transmitAlwaysOffset + pointerSize;
			const std::size_t snapshotOffset = nextOffset + pointerSize;
			std::uintptr_t current = head, last = 0, frameVtable = 0;
			for (int i = 0; i < count; ++i)
			{
				if (!IsReadableMemory(reinterpret_cast<const void *>(current), snapshotOffset + pointerSize))
				{
					error = "current retained-frame node is unreadable";
					return false;
				}
				std::uintptr_t vtable = 0, fromBaseline = 0, transmitAlways = 0, next = 0, snapshot = 0;
				if (!SafeRead(current, vtable) || !SafeRead(current + fromBaselineOffset, fromBaseline) ||
					!SafeRead(current + transmitAlwaysOffset, transmitAlways) ||
					!SafeRead(current + nextOffset, next) || !SafeRead(current + snapshotOffset, snapshot))
				{
					error = "current retained-frame fields are unreadable";
					return false;
				}
				if (i == 0) frameVtable = vtable;
				if (!vtable || vtable != frameVtable || fromBaseline || transmitAlways || snapshot)
				{
					error = "current frame contains pointer-owned state; refusing in-place frame reuse";
					return false;
				}

				const std::size_t bitsOffset = pointerSize + 8;
				const std::size_t nextWriteOffset = 256 + 8 + 3 * pointerSize;
				if (!IsWritableMemory(reinterpret_cast<const void *>(current + pointerSize), 8) ||
					!IsWritableMemory(reinterpret_cast<const void *>(current + bitsOffset), 256) ||
					!IsWritableMemory(reinterpret_cast<const void *>(current + nextWriteOffset), pointerSize))
				{
					error = "one or more live CClientFrame restore destinations are not writable";
					return false;
				}
				nodes.push_back(current);
				last = current;
				current = next;
				if (i + 1 < count && !current)
				{
					error = "current retained-frame list ended before manager count";
					return false;
				}
			}
			if (last != tail || current)
			{
				error = "current retained-frame list length/tail disagrees with manager header";
				return false;
			}
			if (!IsWritableMemory(reinterpret_cast<const void *>(manager + pointerSize), pointerSize * 2) ||
				!IsWritableMemory(reinterpret_cast<const void *>(manager + 3 * pointerSize), sizeof(int)))
			{
				error = "client frame-manager head/tail/count fields are not writable";
				return false;
			}
			return true;
		}

		// Preconditions are established by ValidateCurrentFrameNodes before the restore
		// transaction starts: node count/order, object readability, null pointer-owned
		// fields, and writability of every field below. This helper performs no further
		// checks and has no failure path after entity/demo state has been committed.
		static void CommitFrameManagerState(std::uintptr_t manager, const std::vector<CheckpointFrame> &saved,
			const std::vector<std::uintptr_t> &nodes)
		{
			const std::size_t pointerSize = sizeof(void *);
			const std::size_t bitsOffset = pointerSize + 8;
			const std::size_t nextOffset = 256 + 8 + 3 * pointerSize;
			for (std::size_t i = 0; i < saved.size(); ++i)
			{
				const std::uintptr_t node = nodes[i];
				const std::uintptr_t next = i + 1 < nodes.size() ? nodes[i + 1] : 0;
				std::memcpy(reinterpret_cast<void *>(node + pointerSize), &saved[i].lastEntity, sizeof(int));
				std::memcpy(reinterpret_cast<void *>(node + pointerSize + 4), &saved[i].tick, sizeof(int));
				std::memcpy(reinterpret_cast<void *>(node + bitsOffset), saved[i].transmitBits.data(), saved[i].transmitBits.size());
				std::memcpy(reinterpret_cast<void *>(node + nextOffset), &next, sizeof(next));
			}
			const std::uintptr_t head = nodes.front();
			const std::uintptr_t tail = nodes.back();
			const int count = static_cast<int>(nodes.size());
			std::memcpy(reinterpret_cast<void *>(manager + pointerSize), &head, sizeof(head));
			std::memcpy(reinterpret_cast<void *>(manager + 2 * pointerSize), &tail, sizeof(tail));
			std::memcpy(reinterpret_cast<void *>(manager + 3 * pointerSize), &count, sizeof(count));
		}

		Scrub001Checkpoint m_Checkpoint;
		DemoPlaybackCursorProbe m_DemoCursorProbe;
		StringTableProbe m_StringTableProbe;

		~Scrub001Observer() { Stop(); }

		bool Start(const std::string &demoPath, const std::string &requestedOutputBase)
		{
			Stop();
			std::string buildError;
			if (!ValidateScrub001TargetBuild(buildError))
			{
				Tier0_Warning("mirv_scrub_001: target build verification failed: %s\\n", buildError.c_str());
				return false;
			}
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
			const std::string livePath = outputBase + ".live.jsonl";
			std::unique_ptr<JsonlWriter> engineWriter(new JsonlWriter(enginePath, kEngineTraceLimit));
			std::unique_ptr<JsonlWriter> liveWriter(new JsonlWriter(livePath, kLiveTraceLimit));
			if (!engineWriter->IsOpen())
			{
				Tier0_Warning("mirv_scrub_001: could not create engine trace: %s\n", enginePath.c_str());
				return false;
			}
			if (!liveWriter->IsOpen())
			{
				Tier0_Warning("mirv_scrub_001: could not create live trace: %s\n", livePath.c_str());
				engineWriter->Close();
				return false;
			}

			std::string frameProbeError;
			m_LastResolveAttempt = GetTickCount64();
			if (!m_FrameProbe.Ready() && !m_FrameProbe.Initialize(frameProbeError))
				Tier0_Warning("mirv_scrub_001: live frame probe unavailable (will retry while playback runs): %s\n", frameProbeError.c_str());
			m_EntityInventory.Initialize();
			m_LastEntityListResolveAttempt = GetTickCount64();
			{
				std::lock_guard<std::mutex> lock(m_Shared.expectedMutex);
				m_Shared.expectedFrames.clear();
			}
			{
				std::lock_guard<std::mutex> lock(m_LiveMutex);
				m_LiveSamples.clear();
				m_HasLastLiveKey = false;
				m_LastFrameAddress = 0;
				m_LastLiveServerTick = -1;
				m_LastLiveManagerCount = -1;
				m_LastLiveLastEntity = -1;
				m_LastLiveTransmitHash = 0;
				m_LastLiveRetainedTicks.clear();
				m_LastProbeError.clear();
				m_LiveWriter = std::move(liveWriter);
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
				m_LivePath = livePath;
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
				<< ",\"live_trace_limit_bytes\":" << kLiveTraceLimit
				<< ",\"engine_trace_limit_bytes\":" << kEngineTraceLimit
				<< ",\"max_demo_input_bytes\":" << kMaxDemoBytes
				<< ",\"parser_mode\":\"independent_full_demo_file_parse\"}";
			std::ostringstream liveStartRow;
			liveStartRow << "{\"type\":\"live_probe_start\""
				<< ",\"frame_manager_probe_ready\":" << (m_FrameProbe.Ready() ? "true" : "false")
				<< ",\"entity_list_probe_ready\":" << (m_EntityInventory.Ready() ? "true" : "false")
				<< ",\"sample_stage\":\"FRAME_NET_UPDATE_END\""
				<< ",\"entity_inventory_interval\":128"
				<< ",\"networked_property_bytes_hashed\":false}";
			{
				std::lock_guard<std::mutex> lock(m_LiveMutex);
				if (m_LiveWriter) m_LiveWriter->Write(liveStartRow.str());
			}
			{
				std::lock_guard<std::mutex> lock(m_EngineMutex);
				if (!m_EngineWriter || !m_LiveWriter)
				{
					Tier0_Warning("mirv_scrub_001: a trace writer was not available.\n");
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
				{
					std::lock_guard<std::mutex> lock(m_LiveMutex);
					if (m_LiveWriter) { m_LiveWriter->Write("{\"type\":\"start_error\"}"); m_LiveWriter->Close(); m_LiveWriter.reset(); }
				}
				Tier0_Warning("mirv_scrub_001: could not start parser worker: %s\n", error.what());
				return false;
			}

			Tier0_Msg("mirv_scrub_001: observer started.\n  Parser: %s\n  Frames: %s\n  Engine: %s\n  Live comparison: %s\n",
				parserPath.c_str(), framePath.c_str(), enginePath.c_str(), livePath.c_str());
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
			std::string parserPath, enginePath, framePath, livePath, result;
			{
				std::lock_guard<std::mutex> lock(m_StatusMutex);
				parserPath = m_ParserPath;
				enginePath = m_EnginePath;
				framePath = m_FramePath;
				livePath = m_LivePath;
				result = m_ParserResult;
			}
			std::size_t liveSamples = 0;
			{
				std::lock_guard<std::mutex> lock(m_LiveMutex);
				liveSamples = m_LiveSamples.size();
			}

			Tier0_Msg(
				"mirv_scrub_001 status:\n"
				"  observer: %s\n"
				"  parser: %s (tick %i, packets %llu, messages %llu, entity changes %llu, %llu bytes)\n"
				"  engine: tick %i / %i, paused %s, skipping %s (%llu rows)\n"
				"  live frames: %llu, manager probe: %s, entity list: %s\n"
				"  result: %s\n  parser file: %s\n  frames file: %s\n  engine file: %s\n  live file: %s\n",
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
				static_cast<unsigned long long>(liveSamples),
				m_FrameProbe.Ready() ? "yes" : "no",
				m_EntityInventory.Ready() ? "yes" : "no",
				result.c_str(), parserPath.c_str(), framePath.c_str(), enginePath.c_str(), livePath.c_str());
		}

		void Stop()
		{
			const bool hadSession = m_Active.exchange(false);
			m_Shared.cancel.store(true);

			if (m_Worker.joinable())
				m_Worker.join();

			{
				const std::string comparisonSummary = BuildLiveComparisonSummary();
				std::lock_guard<std::mutex> lock(m_LiveMutex);
				if (m_LiveWriter)
				{
					m_LiveWriter->Write(comparisonSummary);
					m_LiveWriter->Close();
					m_LiveWriter.reset();
				}
			}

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
		ClientFrameManagerProbe m_FrameProbe;
		ClientEntityInventoryProbe m_EntityInventory;
		std::mutex m_LiveMutex;
		std::unique_ptr<JsonlWriter> m_LiveWriter;
		std::vector<LiveFrameMetadata> m_LiveSamples;
		bool m_HasLastLiveKey = false;
		std::uintptr_t m_LastFrameAddress = 0;
		int m_LastLiveServerTick = -1;
		int m_LastLiveManagerCount = -1;
		int m_LastLiveLastEntity = -1;
		std::uint64_t m_LastLiveTransmitHash = 0;
		std::vector<int> m_LastLiveRetainedTicks;
		std::string m_LastProbeError;
		std::uint64_t m_LastResolveAttempt = 0;
		std::uint64_t m_LastEntityListResolveAttempt = 0;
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
		std::string m_LivePath;
		std::string m_ParserResult = "idle";
		std::string m_CheckpointDiagnosticPath;
		std::ofstream m_CheckpointDiagnosticFile;
		std::uint64_t m_CheckpointDiagnosticBytes = 0;
		unsigned m_CheckpointDiagnosticRowsSinceFlush = 0;
		bool m_CheckpointDiagnosticLimitReached = false;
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

void Scrub001Observer_OnClientFrameStage()
{
	g_Scrub001Observer.OnClientFrameStage();
}

CON_COMMAND(mirv_scrub_001, "SCRUB-001 offline parser and read-only live client-frame comparison (start/status/stop)")
{
	if (!args || args->ArgC() < 2)
	{
		Tier0_Msg(
			"mirv_scrub_001 start <demo.dem> [output-prefix]\n"
			"mirv_scrub_001 status\n"
			"mirv_scrub_001 stop\n"
			"mirv_scrub_001 checkpoint capture|restore|status|clear\n"
			"Capture and restore automatically append detailed JSONL diagnostics under %TEMP%.\n"
			"The demo must already be playing; the supplied path must identify that same demo.\n"
			"The parser reads the complete demo independently. Live CClientFrame sampling runs at FRAME_NET_UPDATE_END.\n");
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

	else if (!_stricmp(action, "checkpoint"))
	{
		if (args->ArgC() < 3)
		{
			Tier0_Msg("mirv_scrub_001 checkpoint capture|restore|status|clear (capture/restore write detailed JSONL diagnostics under %TEMP%)\n");
			return;
		}
		const char *checkpointAction = args->ArgV(2);
		std::string report;
		bool ok = true;
		if (!_stricmp(checkpointAction, "capture"))
			ok = g_Scrub001Observer.CaptureCheckpoint(report);
		else if (!_stricmp(checkpointAction, "restore"))
			ok = g_Scrub001Observer.RestoreCheckpoint(report);
		else if (!_stricmp(checkpointAction, "status"))
			report = g_Scrub001Observer.CheckpointStatus();
		else if (!_stricmp(checkpointAction, "clear"))
		{
			g_Scrub001Observer.ClearCheckpoint();
			report = "checkpoint cleared";
		}
		else
		{
			Tier0_Warning("mirv_scrub_001 checkpoint: unknown action '%s'\n", checkpointAction);
			return;
		}
		if (ok) Tier0_Msg("mirv_scrub_001 checkpoint: %s\n", report.c_str());
		else Tier0_Warning("mirv_scrub_001 checkpoint: %s\n", report.c_str());
	}
	else
	{
		Tier0_Warning("mirv_scrub_001: unknown action '%s'. Use start, status or stop.\n", action);
	}
}
