#include <windows.h>

typedef struct {
  WORD  cDims;
  WORD  fFeatures;
  DWORD cbElements;
  DWORD cLocks;
  void *pvData;
} RZ_SAFEARRAY;

#define RZ_FADF_RECORD      0x0020
#define RZ_FADF_HAVEVARTYPE 0x0080
#define RZ_FADF_BSTR        0x0100
#define RZ_FADF_UNKNOWN     0x0200
#define RZ_FADF_DISPATCH    0x0400
#define RZ_FADF_VARIANT     0x0800

#define RZ_VT_EMPTY     0
#define RZ_VT_BSTR      8
#define RZ_VT_DISPATCH  9
#define RZ_VT_VARIANT   12
#define RZ_VT_UNKNOWN   13
#define RZ_VT_RECORD    36

HRESULT WINAPI rz_SafeArrayGetVartype(const RZ_SAFEARRAY *psa, WORD *pvt) {
  WORD f;
  if (!psa || !pvt) return (HRESULT)0x80070057UL; /* E_INVALIDARG */
  f = psa->fFeatures;
  if (f & RZ_FADF_RECORD)      { *pvt = RZ_VT_RECORD;   return 0; }
  if (f & RZ_FADF_BSTR)        { *pvt = RZ_VT_BSTR;     return 0; }
  if (f & RZ_FADF_UNKNOWN)     { *pvt = RZ_VT_UNKNOWN;  return 0; }
  if (f & RZ_FADF_DISPATCH)    { *pvt = RZ_VT_DISPATCH; return 0; }
  if (f & RZ_FADF_VARIANT)     { *pvt = RZ_VT_VARIANT;  return 0; }
  if (f & RZ_FADF_HAVEVARTYPE) { *pvt = (WORD)(((const DWORD *)psa)[-1]); return 0; }
  *pvt = RZ_VT_EMPTY;
  return (HRESULT)0x80070057UL; /* E_INVALIDARG */
}

BOOL WINAPI DllMainCRTStartup(HINSTANCE h, DWORD r, LPVOID p) {
  (void)h; (void)r; (void)p;
  return TRUE;
}
