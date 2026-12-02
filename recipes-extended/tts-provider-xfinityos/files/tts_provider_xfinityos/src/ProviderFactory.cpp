#include "XfinityOSProvider.h"

using namespace rdk::tts;

extern "C"
ITTSProvider* CreateProvider()
{
    return new XfinityOSProvider();
}

extern "C"
void DestroyProvider(ITTSProvider* provider)
{
    delete provider;
}