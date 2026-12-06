float main(bool front : SV_IsFrontFace) : SV_Target0 { return (front ? 1.0 : 2.0) / 255.0; }
