#pragma once

// Minimal Source 1 ABI mirrors used only by the experimental SCRUB-001 probe.
// These are not SDK class implementations. Keep members in Source declaration
// order and use runtime validation before reading or writing engine memory.

#include <cstdint>
#include <cstddef>

namespace Scrub001EngineAbi
{
	constexpr int kMaxOsPath = 260;
	constexpr std::uint8_t kGetOverflow = 0x2;

	enum SendPropType : int
	{
		DPT_Int = 0,
		DPT_Float,
		DPT_Vector,
		DPT_VectorXY,
		DPT_String,
		DPT_Array,
		DPT_DataTable
	};

	struct RecvProp;
	struct RecvTable;

	struct DVariant
	{
		union
		{
			float m_Float;
			int m_Int;
			const char *m_pString;
			void *m_pData;
			float m_Vector[3];
		};
		SendPropType m_Type;
	};

	using RecvVarProxyFn = void (*)(const struct CRecvProxyData *pData, void *pStruct, void *pOut);
	using ArrayLengthRecvProxyFn = void (*)(void *pStruct, int objectId, int currentArrayLength);
	using DataTableRecvVarProxyFn = void (*)(const RecvProp *prop, void **pOut, void *pData, int objectId);

	struct RecvProp
	{
		const char *m_pVarName;
		SendPropType m_RecvType;
		int m_Flags;
		int m_StringBufferSize;
		bool m_bInsideArray;
		const void *m_pExtraData;
		RecvProp *m_pArrayProp;
		ArrayLengthRecvProxyFn m_ArrayLengthProxy;
		RecvVarProxyFn m_ProxyFn;
		DataTableRecvVarProxyFn m_DataTableProxyFn;
		RecvTable *m_pDataTable;
		int m_Offset;
		int m_ElementStride;
		int m_nElements;
		const char *m_pParentArrayPropName;

		SendPropType GetType() const { return m_RecvType; }
		RecvTable *GetDataTable() const { return m_pDataTable; }
		RecvVarProxyFn GetProxyFn() const { return m_ProxyFn; }
		DataTableRecvVarProxyFn GetDataTableProxyFn() const { return m_DataTableProxyFn; }
		int GetOffset() const { return m_Offset; }
		RecvProp *GetArrayProp() const { return m_pArrayProp; }
		int GetNumElements() const { return m_nElements; }
		int GetElementStride() const { return m_ElementStride; }
	};

	struct RecvTable
	{
		RecvProp *m_pProps;
		int m_nProps;
		void *m_pDecoder;
		const char *m_pNetTableName;
		bool m_bInitialized;
		bool m_bInMainList;

		int GetNumProps() const { return m_nProps; }
		RecvProp *GetPropByIndex(int index) const
		{
			return index >= 0 && index < m_nProps ? &m_pProps[index] : nullptr;
		}
	};

	struct CRecvProxyData
	{
		const RecvProp *m_pRecvProp;
		DVariant m_Value;
		int m_iElement;
		int m_ObjectID;
	};

	// Source CUtlBuffer read-window prefix and its get-overflow callback.
	// The callback member-pointer representation is asserted below because
	// stream demo restoration invokes the engine's existing refill callback.
	struct CUtlMemoryPrefix
	{
		void *m_pMemory;
		int m_nAllocationCount;
		int m_nGrowSize;
	};

	struct CUtlBuffer
	{
		using UtlBufferOverflowFunc_t = bool (CUtlBuffer::*)(int);

		CUtlMemoryPrefix m_Memory;
		int m_Get;
		int m_Put;
		std::uint8_t m_Error;
		std::uint8_t m_Flags;
		std::uint8_t m_Reserved;
#if defined(_GAMECONSOLE)
		std::uint8_t m_Pad;
#endif
		int m_nTab;
		int m_nMaxPut;
		int m_nOffset;
		UtlBufferOverflowFunc_t m_GetOverflowFunc;
		UtlBufferOverflowFunc_t m_PutOverflowFunc;

		int TellGet() const { return m_Get; }
		int TellMaxPut() const { return m_nMaxPut; }

		bool InvokeGetOverflow(int nSize)
		{
			return m_GetOverflowFunc ? (this->*m_GetOverflowFunc)(nSize) : false;
		}
	};

	// Source public/globalvars_base.h layout. The final two integer fields
	// are private in the SDK class but remain part of the object ABI.
	struct CGlobalVarsBaseProbeLayout
	{
		float realtime;
		int framecount;
		float absoluteframetime;
		float curtime;
		float frametime;
		int maxClients;
		int tickcount;
		float intervalPerTick;
		float interpolationAmount;
		int simTicksThisFrame;
		int networkProtocol;
		void *saveData;
		bool isClient;
		int timestampNetworkingBase;
		int timestampRandomizeWindow;
	};

	struct DemoCmdInfo
	{
		int flags;
		float viewOrigin[3];
		float viewAngles[3];
		float localViewAngles[3];
		float viewOrigin2[3];
		float viewAngles2[3];
		float localViewAngles2[3];
	};

	struct DemoCommandQueue
	{
		int tick;
		DemoCmdInfo info;
		int filepos;
	};

	template <typename T>
	struct CUtlVector
	{
		T *m_pMemory;
		int m_nAllocationCount;
		int m_nGrowSize;
		int m_Size;
		T *m_pElements;
	};

	struct NetAddress
	{
		int type;
		unsigned char ip[4];
		unsigned short port;
	};

	struct BfRead
	{
		const unsigned char *m_pData;
		int m_nDataBytes;
		int m_nDataBits;
		int m_iCurBit;
		bool m_bOverflow;
		bool m_bAssertOnOverflow;
		const char *m_pDebugName;
	};

	struct NetPacket
	{
		NetAddress from;
		int source;
		double received;
		unsigned char *data;
		BfRead message;
		int size;
		int wiresize;
		bool stream;
		NetPacket *pNext;
	};

	struct demoheader_t
	{
		char demofilestamp[8];
		int demoprotocol;
		int networkprotocol;
		char servername[kMaxOsPath];
		char clientname[kMaxOsPath];
		char mapname[kMaxOsPath];
		char gamedirectory[kMaxOsPath];
		float playback_time;
		int playback_ticks;
		int playback_frames;
		int signonlength;
	};

	struct DemoFile
	{
		char fileName[kMaxOsPath];
		demoheader_t header;
		CUtlBuffer *buffer;
		bool allowHeaderWrite;
		bool isStreamBuffer;
	};

	struct DemoPlayerPrefix
	{
		void *vtable;
		DemoFile file;
		int startTick;
		int previousTick;
		NetPacket demoPacket;
		bool playingBack;
		bool playbackPaused;
		float autoResumeTime;
		float playbackRateModifier;
		int skipToTick;
		int endTick;
		bool loading;
		unsigned int skipPacketsPlayed;
		CUtlVector<DemoCommandQueue> destCmdInfo;
		DemoCmdInfo lastCmdInfo;
		bool interpolateView;
		bool resetInterpolation;
	};

	struct ClockDriftState
	{
		float clockOffsets[16];
		int currentClockOffset;
		int serverTick;
		int clientTick;
	};

	struct PackedEntityProbeLayout
	{
		void *serverClass;
		void *clientClass;
		int entityIndex;
		int referenceCount;
		CUtlVector<std::uint8_t> recipients;
		void *data;
		int bits;
		void *changeFrameList;
		std::uint32_t snapshotFlags;
	};

	// Source CBaseClientState's first three polymorphic bases are
	// INetChannelHandler, IConnectionlessPacketHandler, IServerMessageHandler.
	// This mirror extends through the two entity-baseline pointer tables.
	struct ServerClassInfoProbeLayout
	{
		void *clientClass;
		char *className;
		char *dataTableName;
		int instanceBaselineIndex;
	};

	struct CBaseClientStatePrefix
	{
		void *baseVtables[3];
		int socket;
		void *netChannel;
		unsigned int challengeNumber;
		double connectTime;
		int retryNumber;
		char retryAddress[kMaxOsPath];
		char *retrySourceTag;
		int retryChallenge;
		int signonState;
		double nextCommandTime;
		int serverCount;
		std::uint64_t gameServerSteamId;
		int currentSequence;
		ClockDriftState clockDrift;
		int deltaTick;
		bool paused;
		float pausedExpireTime;
		int viewEntity;
		int playerSlot;
		// The Dec-23 TF2 target binary places these level-name buffers at
		// 0x1CC and 0x2D0 respectively, each with MAX_OSPATH (260) bytes.
		// Its CBaseClientState constructor zeroes the 0x8000-byte baseline
		// pointer array at +0x3D8 and the server-class pointer at +0x83D8.
		char levelFileName[kMaxOsPath];
		char levelBaseName[kMaxOsPath];
		int maxClients;
		PackedEntityProbeLayout *entityBaselines[2][2048];
		ServerClassInfoProbeLayout *serverClasses;
		int numServerClasses;
		int serverClassBits;
	};

	struct INetworkStringTableProbe;
	using StringTableChangedFn = void (*)(void *object, INetworkStringTableProbe *table,
		int stringNumber, const char *newString, const void *newData);

	class INetworkStringTableProbe
	{
	public:
		virtual ~INetworkStringTableProbe() {}
		virtual const char *GetTableName() const = 0;
		virtual int GetTableId() const = 0;
		virtual int GetNumStrings() const = 0;
		virtual int GetMaxStrings() const = 0;
		virtual int GetEntryBits() const = 0;
		virtual void SetTick(int tick) = 0;
		virtual bool ChangedSinceTick(int tick) const = 0;
		virtual int AddString(bool isServer, const char *value, int length = -1, const void *userData = nullptr) = 0;
		virtual const char *GetString(int stringNumber) = 0;
		virtual void SetStringUserData(int stringNumber, int length, const void *userData) = 0;
		virtual const void *GetStringUserData(int stringNumber, int *length) = 0;
		virtual int FindStringIndex(const char *value) = 0;
		virtual void SetStringChangedCallback(void *object, StringTableChangedFn callback) = 0;
	};

	class INetworkStringTableContainerProbe
	{
	public:
		virtual ~INetworkStringTableContainerProbe() {}
		virtual INetworkStringTableProbe *CreateStringTable(const char *name, int maxEntries,
			int userDataFixedSize = 0, int userDataNetworkBits = 0) = 0;
		virtual void RemoveAllTables() = 0;
		virtual INetworkStringTableProbe *FindTable(const char *name) const = 0;
		virtual INetworkStringTableProbe *GetTable(int tableId) const = 0;
		virtual int GetNumTables() const = 0;
		virtual INetworkStringTableProbe *CreateStringTableEx(const char *name, int maxEntries,
			int userDataFixedSize = 0, int userDataNetworkBits = 0, bool isFileNames = false) = 0;
		virtual void SetAllowClientSideAddString(INetworkStringTableProbe *table, bool allow) = 0;
	};

	// Public INetChannelInfo / INetChannel method order, reduced to the API
	// needed for demo sequence checkpointing. Keep every preceding virtual in
	// declaration order: this is an ABI mirror, not a source-compatible wrapper.
	class INetChannelInfoProbe
	{
	public:
		virtual const char *GetName() const = 0;
		virtual const char *GetAddress() const = 0;
		virtual float GetTime() const = 0;
		virtual float GetTimeConnected() const = 0;
		virtual int GetBufferSize() const = 0;
		virtual int GetDataRate() const = 0;
		virtual bool IsLoopback() const = 0;
		virtual bool IsTimingOut() const = 0;
		virtual bool IsPlayback() const = 0;
		virtual float GetLatency(int flow) const = 0;
		virtual float GetAvgLatency(int flow) const = 0;
		virtual float GetAvgLoss(int flow) const = 0;
		virtual float GetAvgChoke(int flow) const = 0;
		virtual float GetAvgData(int flow) const = 0;
		virtual float GetAvgPackets(int flow) const = 0;
		virtual int GetTotalData(int flow) const = 0;
		virtual int GetSequenceNr(int flow) const = 0;
		virtual bool IsValidPacket(int flow, int frameNumber) const = 0;
		virtual float GetPacketTime(int flow, int frameNumber) const = 0;
		virtual int GetPacketBytes(int flow, int frameNumber, int group) const = 0;
		virtual bool GetStreamProgress(int flow, int *received, int *total) const = 0;
		virtual float GetTimeSinceLastReceived() const = 0;
		virtual float GetCommandInterpolationAmount(int flow, int frameNumber) const = 0;
		virtual void GetPacketResponseLatency(int flow, int frameNumber, int *latencyMsecs, int *choke) const = 0;
		virtual void GetRemoteFramerate(float *frameTime, float *frameTimeStdDeviation) const = 0;
		virtual float GetTimeoutSeconds() const = 0;
	};

	struct netadr_s;
	struct netpacket_s;
	class INetMessage;
	class INetChannelHandler;
	class IDemoRecorder;
	class bf_write;

	class INetChannelProbe : public INetChannelInfoProbe
	{
	public:
		virtual ~INetChannelProbe() {}
		virtual void SetDataRate(float rate) = 0;
		virtual bool RegisterMessage(INetMessage *message) = 0;
		virtual bool StartStreaming(unsigned int challengeNumber) = 0;
		virtual void ResetStreaming() = 0;
		virtual void SetTimeout(float seconds) = 0;
		virtual void SetDemoRecorder(IDemoRecorder *recorder) = 0;
		virtual void SetChallengeNr(unsigned int challengeNumber) = 0;
		virtual void Reset() = 0;
		virtual void Clear() = 0;
		virtual void Shutdown(const char *reason) = 0;
		virtual void ProcessPlayback() = 0;
		virtual bool ProcessStream() = 0;
		virtual void ProcessPacket(netpacket_s *packet, bool hasHeader) = 0;
		virtual bool SendNetMsg(INetMessage &message, bool forceReliable = false, bool voice = false) = 0;
		virtual bool SendData(bf_write &message, bool reliable = true) = 0;
		virtual bool SendFile(const char *filename, unsigned int transferId) = 0;
		virtual void DenyFile(const char *filename, unsigned int transferId) = 0;
		virtual void RequestFile_OLD(const char *filename, unsigned int transferId) = 0;
		virtual void SetChoked() = 0;
		virtual int SendDatagram(bf_write *data) = 0;
		virtual bool Transmit(bool onlyReliable = false) = 0;
		virtual const netadr_s &GetRemoteAddress() const = 0;
		virtual INetChannelHandler *GetMsgHandler() const = 0;
		virtual int GetDropNumber() const = 0;
		// The Dec-23 TF2 engine vtable exposes SetSequenceData at slot 51.
		// GetSocket, GetChallengeNr and GetSequenceData are not virtual slots
		// in this binary; do not add them here or the call below will be misaligned.
		virtual void SetSequenceData(int outSequence, int inSequence, int outSequenceAck) = 0;
	};

	static_assert(sizeof(ClockDriftState) == 76, "unexpected Source CClockDriftMgr ABI");
	static_assert(sizeof(ServerClassInfoProbeLayout) == (sizeof(void *) == 8 ? 32 : 16), "unexpected Source C_ServerClassInfo ABI");
	static_assert(offsetof(CBaseClientStatePrefix, serverClasses) == (sizeof(void *) == 8 ? 33752 : 17344), "unexpected CBaseClientState server-class ABI");
#if defined(_WIN64)
	static_assert(sizeof(CGlobalVarsBaseProbeLayout) == 0x48, "unexpected x64 CGlobalVarsBase size");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, curtime) == 0x0C, "unexpected x64 CGlobalVarsBase curtime offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, tickcount) == 0x18, "unexpected x64 CGlobalVarsBase tickcount offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, intervalPerTick) == 0x1C, "unexpected x64 CGlobalVarsBase tick interval offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, interpolationAmount) == 0x20, "unexpected x64 CGlobalVarsBase interpolation offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, saveData) == 0x30, "unexpected x64 CGlobalVarsBase save-data offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, isClient) == 0x38, "unexpected x64 CGlobalVarsBase client flag offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, timestampNetworkingBase) == 0x3C, "unexpected x64 CGlobalVarsBase timestamp base offset");
	static_assert(offsetof(CGlobalVarsBaseProbeLayout, timestampRandomizeWindow) == 0x40, "unexpected x64 CGlobalVarsBase timestamp randomization offset");
	static_assert(sizeof(RecvProp) == 0x60, "unexpected TF2 x64 RecvProp size");
	static_assert(offsetof(RecvProp, m_StringBufferSize) == 0x10, "unexpected TF2 x64 RecvProp string-size offset");
	static_assert(offsetof(RecvProp, m_ProxyFn) == 0x30, "unexpected TF2 x64 RecvProp proxy offset");
	static_assert(offsetof(RecvProp, m_Offset) == 0x48, "unexpected TF2 x64 RecvProp offset member");
	static_assert(offsetof(RecvProp, m_ElementStride) == 0x4C, "unexpected TF2 x64 RecvProp stride member");
	static_assert(offsetof(RecvProp, m_nElements) == 0x50, "unexpected TF2 x64 RecvProp element-count member");
	static_assert(sizeof(RecvTable) == 0x28, "unexpected TF2 x64 RecvTable size");
#endif
#if defined(_WIN64)
	static_assert(sizeof(CUtlVector<std::uint8_t>) == 0x20, "unexpected x64 CUtlVector size");
	static_assert(offsetof(CUtlVector<std::uint8_t>, m_pMemory) == 0x00, "unexpected x64 CUtlVector memory offset");
	static_assert(offsetof(CUtlVector<std::uint8_t>, m_nAllocationCount) == 0x08, "unexpected x64 CUtlVector allocation-count offset");
	static_assert(offsetof(CUtlVector<std::uint8_t>, m_nGrowSize) == 0x0C, "unexpected x64 CUtlVector grow-size offset");
	static_assert(offsetof(CUtlVector<std::uint8_t>, m_Size) == 0x10, "unexpected x64 CUtlVector size offset");
	static_assert(offsetof(CUtlVector<std::uint8_t>, m_pElements) == 0x18, "unexpected x64 CUtlVector elements offset");
#endif
	static_assert(sizeof(PackedEntityProbeLayout) == (sizeof(void *) == 8 ? 88 : 52), "unexpected Source PackedEntity ABI");
#if defined(_WIN64)
	static_assert(offsetof(PackedEntityProbeLayout, recipients) == 0x18, "unexpected x64 PackedEntity recipients offset");
	static_assert(offsetof(PackedEntityProbeLayout, data) == 0x38, "unexpected x64 PackedEntity data offset");
	static_assert(offsetof(PackedEntityProbeLayout, bits) == 0x40, "unexpected x64 PackedEntity bits offset");
	static_assert(offsetof(PackedEntityProbeLayout, changeFrameList) == 0x48, "unexpected x64 PackedEntity changelist offset");
	static_assert(offsetof(PackedEntityProbeLayout, snapshotFlags) == 0x50, "unexpected x64 PackedEntity snapshot flags offset");
#endif
	static_assert(offsetof(CBaseClientStatePrefix, socket) == 3 * sizeof(void *), "unexpected CBaseClientState base ABI");
	static_assert(offsetof(CBaseClientStatePrefix, netChannel) == (sizeof(void *) == 8 ? 32 : 16), "unexpected CBaseClientState netchannel ABI");
	static_assert(offsetof(CBaseClientStatePrefix, currentSequence) == (sizeof(void *) == 8 ? 360 : 336), "unexpected CBaseClientState sequence ABI");
	static_assert(offsetof(CBaseClientStatePrefix, clockDrift) == (sizeof(void *) == 8 ? 364 : 340), "unexpected CBaseClientState clock ABI");
	static_assert(offsetof(CBaseClientStatePrefix, deltaTick) == (sizeof(void *) == 8 ? 440 : 416), "unexpected CBaseClientState delta ABI");
	static_assert(offsetof(CBaseClientStatePrefix, entityBaselines) == (sizeof(void *) == 8 ? 984 : 960), "unexpected CBaseClientState baselines ABI");
	static_assert(sizeof(CBaseClientStatePrefix::entityBaselines) == (sizeof(void *) == 8 ? 0x8000 : 0x4000), "unexpected CBaseClientState baseline-table size");
	static_assert(offsetof(CBaseClientStatePrefix, serverClasses) == offsetof(CBaseClientStatePrefix, entityBaselines) + sizeof(CBaseClientStatePrefix::entityBaselines), "unexpected CBaseClientState server-class pointer position");
#if defined(_WIN64)
	static_assert(offsetof(CBaseClientStatePrefix, levelBaseName) == 0x2D0, "unexpected Dec-23 TF2 level-base-name offset");
	static_assert(offsetof(CBaseClientStatePrefix, maxClients) == 0x3D4, "unexpected Dec-23 TF2 max-clients offset");
	static_assert(offsetof(CBaseClientStatePrefix, serverClasses) == 0x83D8, "unexpected Dec-23 TF2 server-class pointer offset");
#endif

	static_assert(sizeof(demoheader_t) == 1072, "unexpected Source demoheader_t ABI");
#if defined(_WIN64)
	// Verified against the uploaded Dec-23-2026 TF2 engine DLL:
	// CDemoPlayer::ReadPacket / InterpolateViewpoint use these exact offsets.
	static_assert(sizeof(DemoFile) == 0x548, "unexpected TF2 x64 CDemoFile ABI");
	static_assert(offsetof(DemoFile, buffer) == 0x538, "unexpected TF2 x64 CDemoFile buffer offset");
	static_assert(offsetof(DemoPlayerPrefix, startTick) == 0x550, "unexpected TF2 x64 demo start-tick offset");
	static_assert(offsetof(DemoPlayerPrefix, previousTick) == 0x554, "unexpected TF2 x64 demo previous-tick offset");
	static_assert(offsetof(DemoPlayerPrefix, demoPacket) == 0x558, "unexpected TF2 x64 demo packet offset");
	static_assert(offsetof(DemoPlayerPrefix, playingBack) == 0x5B0, "unexpected TF2 x64 demo playback flag offset");
	static_assert(offsetof(DemoPlayerPrefix, playbackPaused) == 0x5B1, "unexpected TF2 x64 demo paused flag offset");
	static_assert(offsetof(DemoPlayerPrefix, autoResumeTime) == 0x5B4, "unexpected TF2 x64 auto-resume offset");
	static_assert(offsetof(DemoPlayerPrefix, playbackRateModifier) == 0x5B8, "unexpected TF2 x64 playback-rate offset");
	static_assert(offsetof(DemoPlayerPrefix, skipToTick) == 0x5BC, "unexpected TF2 x64 skip-to-tick offset");
	static_assert(offsetof(DemoPlayerPrefix, endTick) == 0x5C0, "unexpected TF2 x64 end-tick offset");
	static_assert(offsetof(DemoPlayerPrefix, loading) == 0x5C4, "unexpected TF2 x64 loading flag offset");
	static_assert(offsetof(DemoPlayerPrefix, skipPacketsPlayed) == 0x5C8, "unexpected TF2 x64 skip-packet count offset");
	static_assert(offsetof(DemoPlayerPrefix, destCmdInfo) == 0x5D0, "unexpected TF2 x64 destination-command vector offset");
	static_assert(offsetof(DemoPlayerPrefix, lastCmdInfo) == 0x5F0, "unexpected TF2 x64 last-command offset");
	static_assert(offsetof(DemoPlayerPrefix, interpolateView) == 0x63C, "unexpected TF2 x64 interpolate-view flag offset");
	static_assert(offsetof(DemoPlayerPrefix, resetInterpolation) == 0x63D, "unexpected TF2 x64 reset-interpolation flag offset");
	static_assert(offsetof(NetPacket, data) == 0x18, "unexpected TF2 x64 netpacket data-pointer offset");
	static_assert(offsetof(NetPacket, message) == 0x20, "unexpected TF2 x64 netpacket bf_read offset");
	static_assert(offsetof(NetPacket, size) == 0x40, "unexpected TF2 x64 netpacket size offset");
	static_assert(offsetof(NetPacket, pNext) == 0x50, "unexpected TF2 x64 netpacket next-pointer offset");
#endif
	static_assert(sizeof(DemoCmdInfo) == 76, "unexpected Source democmdinfo_t ABI");
	static_assert(sizeof(DemoCommandQueue) == 84, "unexpected Source DemoCommandQueue ABI");
	static_assert(sizeof(NetAddress) == 12, "unexpected Source netadr_t ABI");
	static_assert(sizeof(BfRead) == (sizeof(void *) == 8 ? 32 : 24), "unexpected Source bf_read ABI");
	static_assert(sizeof(NetPacket) == (sizeof(void *) == 8 ? 88 : 72), "unexpected Source netpacket_t ABI");
	static_assert(sizeof(CUtlVector<DemoCommandQueue>) == (sizeof(void *) == 8 ? 32 : 20), "unexpected Source CUtlVector ABI");
	static_assert(offsetof(DemoPlayerPrefix, file) == sizeof(void *), "unexpected CDemoPlayer prefix ABI");
	static_assert(offsetof(DemoPlayerPrefix, startTick) == sizeof(void *) + sizeof(DemoFile), "unexpected CDemoPlayer prefix ABI");
	static_assert(offsetof(CUtlBuffer, m_Get) == sizeof(void *) + 8, "unexpected Source CUtlBuffer prefix ABI");
	static_assert(offsetof(CUtlBuffer, m_nMaxPut) == sizeof(void *) + 24, "unexpected Source CUtlBuffer prefix ABI");
	static_assert(offsetof(CUtlBuffer, m_GetOverflowFunc) == sizeof(void *) + 32,
		"unexpected Source CUtlBuffer get-overflow callback ABI");
	static_assert(sizeof(CUtlBuffer::UtlBufferOverflowFunc_t) == sizeof(void *),
		"unexpected Source CUtlBuffer member-function pointer ABI");
	static_assert(offsetof(RecvTable, m_pProps) == 0, "unexpected Source RecvTable ABI");
	static_assert(offsetof(RecvProp, m_pVarName) == 0, "unexpected Source RecvProp ABI");
	static_assert(sizeof(DVariant) == (sizeof(void *) == 8 ? 24 : 16), "unexpected Source DVariant ABI");
}

using Scrub001EngineAbi::ArrayLengthRecvProxyFn;
using Scrub001EngineAbi::CRecvProxyData;
using Scrub001EngineAbi::CUtlBuffer;
using Scrub001EngineAbi::DataTableRecvVarProxyFn;
using Scrub001EngineAbi::DemoCommandQueue;
using Scrub001EngineAbi::DemoPlayerPrefix;
using Scrub001EngineAbi::DemoFile;
using Scrub001EngineAbi::DPT_Array;
using Scrub001EngineAbi::DPT_DataTable;
using Scrub001EngineAbi::DPT_Float;
using Scrub001EngineAbi::DPT_Int;
using Scrub001EngineAbi::DPT_String;
using Scrub001EngineAbi::DPT_Vector;
using Scrub001EngineAbi::DPT_VectorXY;
using Scrub001EngineAbi::demoheader_t;
using Scrub001EngineAbi::RecvProp;
using Scrub001EngineAbi::RecvTable;
using Scrub001EngineAbi::RecvVarProxyFn;
using Scrub001EngineAbi::SendPropType;
using Scrub001EngineAbi::INetworkStringTableProbe;
using Scrub001EngineAbi::INetworkStringTableContainerProbe;
using Scrub001EngineAbi::INetChannelProbe;
using Scrub001EngineAbi::kGetOverflow;
using Scrub001EngineAbi::kMaxOsPath;
