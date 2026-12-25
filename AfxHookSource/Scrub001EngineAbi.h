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
		RecvProp *GetProp(int index) const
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

	// Prefix through m_nOffset from Source's CUtlBuffer. Later members are not
	// needed by the probe. CUtlMemory<T> is pointer + allocation count + grow size.
	struct CUtlMemoryPrefix
	{
		void *m_pMemory;
		int m_nAllocationCount;
		int m_nGrowSize;
	};

	struct CUtlBuffer
	{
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

		int TellGet() const { return m_Get; }
		int TellMaxPut() const { return m_nMaxPut; }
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

	static_assert(sizeof(demoheader_t) == 1072, "unexpected Source demoheader_t ABI");
	static_assert(offsetof(CUtlBuffer, m_Get) == sizeof(void *) + 8, "unexpected Source CUtlBuffer prefix ABI");
	static_assert(offsetof(CUtlBuffer, m_nMaxPut) == sizeof(void *) + 24, "unexpected Source CUtlBuffer prefix ABI");
	static_assert(offsetof(RecvTable, m_pProps) == 0, "unexpected Source RecvTable ABI");
	static_assert(offsetof(RecvProp, m_pVarName) == 0, "unexpected Source RecvProp ABI");
	static_assert(sizeof(DVariant) == (sizeof(void *) == 8 ? 24 : 16), "unexpected Source DVariant ABI");
}

using Scrub001EngineAbi::ArrayLengthRecvProxyFn;
using Scrub001EngineAbi::CRecvProxyData;
using Scrub001EngineAbi::CUtlBuffer;
using Scrub001EngineAbi::DataTableRecvVarProxyFn;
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
using Scrub001EngineAbi::kGetOverflow;
using Scrub001EngineAbi::kMaxOsPath;
