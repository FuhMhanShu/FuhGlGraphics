
uniform sampler2D uSsao;      // unit 6: G15 AO factor (1 = unoccluded)
uniform int uSsaoEnabled;
#ifdef FEW_SAMPLERS
#define uHbao uSsao           // unit 6 holds the one that is on
#else
uniform sampler2D uHbao;      // unit 24: G31 horizon-based AO factor (preferred when on)
#endif
uniform int uHbaoEnabled;
