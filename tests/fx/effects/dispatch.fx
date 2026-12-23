texture Out { Width = 64; Height = 64; Format = RGBA8; };
storage UOut { Texture = Out; };
[numthreads(8, 8, 1)]
void Main(uint3 id : SV_DispatchThreadID) { tex2Dstore(UOut, id.xy, 1.0); }
technique Flood { pass { ComputeShader = Main; DispatchSizeX = 60000; DispatchSizeY = 60000; } }
