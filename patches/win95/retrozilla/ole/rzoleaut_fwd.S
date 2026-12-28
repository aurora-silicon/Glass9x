.text
.macro FWD name
.globl _fwd_\name
_fwd_\name:
  jmp *__imp__\name
.endm

FWD SysAllocString
FWD SysAllocStringLen
FWD SysFreeString
FWD SysStringLen
FWD VariantInit
FWD VariantClear
FWD VariantCopy
FWD VariantChangeType
FWD SafeArrayGetDim
FWD SafeArrayGetUBound
FWD SafeArrayGetLBound
FWD SafeArrayAccessData
FWD SafeArrayUnaccessData
FWD SafeArrayGetElement
FWD SafeArrayDestroyData
FWD SysStringByteLen
FWD SysAllocStringByteLen
FWD GetErrorInfo
FWD SetErrorInfo
FWD CreateErrorInfo
FWD SafeArrayCreateVector
