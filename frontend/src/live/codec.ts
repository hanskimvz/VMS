// WebCodecs 에 넘길 코덱 문자열을 키프레임의 SPS 에서 만든다.
// 엔진은 키프레임마다 파라미터 세트를 붙여 보내므로 키프레임 하나만 있으면 된다.

function hex(value: number, width = 2): string {
  return value.toString(16).padStart(width, '0')
}

// Annex B 데이터에서 조건에 맞는 첫 NAL 의 앞부분(최대 64바이트)을 찾는다.
// 영상 슬라이스(isSlice)가 먼저 나오면 그 뒤에는 파라미터 세트가 없으므로 그만둔다.
function findNal(
  data: Uint8Array,
  isWanted: (firstByte: number) => boolean,
  isSlice: (firstByte: number) => boolean,
): Uint8Array | null {
  for (let i = 0; i + 3 < data.length; ++i) {
    if (data[i] !== 0 || data[i + 1] !== 0 || data[i + 2] !== 1) {
      continue
    }
    const start = i + 3
    const first = data[start] ?? 0
    if (isWanted(first)) {
      return data.subarray(start, Math.min(start + 64, data.length))
    }
    if (isSlice(first)) {
      return null
    }
    i = start
  }
  return null
}

// 시작 코드와 헷갈리지 않게 넣은 바이트(00 00 03 의 03)를 뺀다.
function removeEmulationPrevention(data: Uint8Array): Uint8Array {
  const out: number[] = []
  let zeros = 0
  for (const byte of data) {
    if (zeros >= 2 && byte === 3) {
      zeros = 0
      continue
    }
    out.push(byte)
    zeros = byte === 0 ? zeros + 1 : 0
  }
  return Uint8Array.from(out)
}

// "avc1.PPCCLL": SPS 의 profile_idc, 제약 플래그, level_idc
function h264Codec(keyframe: Uint8Array): string | null {
  const sps = findNal(
    keyframe,
    (byte) => (byte & 0x1f) === 7,
    (byte) => (byte & 0x1f) >= 1 && (byte & 0x1f) <= 5,
  )
  if (!sps || sps.length < 4) {
    return null
  }
  return `avc1.${hex(sps[1] ?? 0)}${hex(sps[2] ?? 0)}${hex(sps[3] ?? 0)}`
}

// "hev1.<프로파일>.<호환 플래그>.<티어+레벨>.<제약 바이트…>" (ISO/IEC 14496-15 부록 E)
function hevcCodec(keyframe: Uint8Array): string | null {
  const nal = findNal(
    keyframe,
    (byte) => ((byte >> 1) & 0x3f) === 33,
    (byte) => ((byte >> 1) & 0x3f) < 32,
  )
  if (!nal) {
    return null
  }
  // NAL 헤더 2바이트, 그다음 1바이트(vps id 등) 뒤에 profile_tier_level 이 온다.
  const sps = removeEmulationPrevention(nal.subarray(2))
  if (sps.length < 13) {
    return null
  }
  const profileByte = sps[1] ?? 0
  const profileSpace = ['', 'A', 'B', 'C'][profileByte >> 6] ?? ''
  const tier = (profileByte & 0x20) !== 0 ? 'H' : 'L'
  const profileIdc = profileByte & 0x1f

  // 호환 플래그 32비트는 비트 순서를 뒤집어 쓴다.
  let compatibility = 0
  for (let i = 0; i < 4; ++i) {
    compatibility = (compatibility << 8) | (sps[2 + i] ?? 0)
  }
  let reversed = 0
  for (let i = 0; i < 32; ++i) {
    reversed = (reversed << 1) | ((compatibility >>> i) & 1)
  }

  // 제약 바이트 6개는 뒤쪽의 0 을 빼고 붙인다.
  const constraints = Array.from(sps.subarray(6, 12))
  while (constraints.length > 0 && constraints[constraints.length - 1] === 0) {
    constraints.pop()
  }
  const level = sps[12] ?? 0

  const parts = [
    `hev1.${profileSpace}${profileIdc}`,
    (reversed >>> 0).toString(16),
    `${tier}${level}`,
    ...constraints.map((byte) => hex(byte)),
  ]
  return parts.join('.')
}

// 지원하지 않는 코덱이거나 SPS 를 찾지 못하면 null.
export function codecString(codec: string, keyframe: Uint8Array): string | null {
  switch (codec) {
    case 'h264':
      return h264Codec(keyframe)
    case 'hevc':
      return hevcCodec(keyframe)
    default:
      return null
  }
}

export function isDecodableCodec(codec: string): boolean {
  return codec === 'h264' || codec === 'hevc'
}
