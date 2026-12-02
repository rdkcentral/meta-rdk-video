#include "ITTSProvider.h"
#include <systemaudioplatform.h>

#include <gst/gst.h>
#include <gst/app/gstappsrc.h>

#include <dlfcn.h>

#include <thread>
#include <memory>
#include <fstream>
#include <iostream>
#include <vector>

using namespace rdk::tts;

typedef ITTSProvider* (*CreateProviderFn)();
typedef void (*DestroyProviderFn)(ITTSProvider*);

class ProviderTestApp
{
public:

    ProviderTestApp() = default;

    ~ProviderTestApp()
    {
        cleanup();
    }

    bool initialize(
            const std::string& pluginPath,
            const std::string& configFile)
    {
        m_libraryHandle =
            dlopen(
                pluginPath.c_str(),
                RTLD_NOW);

        if (!m_libraryHandle)
        {
            std::cout
                << "dlopen failed: "
                << dlerror()
                << std::endl;

            return false;
        }

        auto createProvider =
            reinterpret_cast<CreateProviderFn>(
                dlsym(
                    m_libraryHandle,
                    "CreateProvider"));

        auto destroyProvider =
            reinterpret_cast<DestroyProviderFn>(
                dlsym(
                    m_libraryHandle,
                    "DestroyProvider"));

        if (!createProvider ||
            !destroyProvider)
        {
            std::cout
                << "Factory symbols not found"
                << std::endl;

            return false;
        }

        m_destroyProvider =
            destroyProvider;

        m_provider.reset(
            createProvider());

        if (!m_provider)
        {
            return false;
        }

        std::ifstream file(configFile);

        if (!file.is_open())
        {
            std::cout
                << "Failed to open config file"
                << std::endl;

            return false;
        }

        m_config.assign(
            std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>());

        if (m_provider->configure(m_config)
                != ProviderStatus::Ok)
        {
            std::cout
                << "configure() failed"
                << std::endl;

            return false;
        }

        if (m_provider->open()
                != ProviderStatus::Ok)
        {
            std::cout
                << "open() failed"
                << std::endl;

            return false;
        }

        gst_init(nullptr, nullptr);

        systemAudioInitialize();

        return true;
    }

    void cancelSpeech()
    {
        if (m_provider)
        {
            std::cout
            << "Cancelling speech..."
            << std::endl;

            m_provider->cancelAll();
        }
        if (m_pipeline) 
        {

            gst_element_set_state(
            m_pipeline,
            GST_STATE_NULL);
        }
            
        if (m_loop) 
        {
            g_main_loop_quit(
                m_loop);
            
        }
        
    }

    void startSpeak(const std::string& text,const std::string& language,double rate)
    {
        if (m_speechThread.joinable()) {
            cancelSpeech();
            m_speechThread.join();
        }

        m_speechThread =
            std::thread(
                [this, text, language, rate]()
                {
                    speak(text, language, rate);
                });
    }


    void listVoices()
    {
        ProviderStatus status;

        auto voices =
        m_provider->listVoices(status);

        if (status != ProviderStatus::Ok)
        {
            std::cout
            << "listVoices failed"
            << std::endl;

            return;
        }

        std::cout
            << "\nAvailable Voices\n"
            << "========================\n";

        for (const auto& voice : voices)
        {
            std::cout
                << "Language : "
                << voice.language
                << "  Voice : "
                << voice.voice
                << "  Default : "
                << (voice.isDefault ? "Yes" : "No")
                << std::endl;
        }
    }

    bool speak(
            const std::string& text,const std::string& language,double rate)
    {
        SynthesisRequest request;

        request.text = text;
        request.language = language;
        request.rate = rate;
        request.pitch = 1.0;
        request.volume = 1.0;

        SynthesisStatus status;

        m_audioSource =
            m_provider->synthesize(
                request,
                m_audioFormat,
                status);

        if (!m_audioSource)
        {
            std::cout
                << "synthesize failed status="
                << static_cast<int>(status)
                << std::endl;

            return false;
        }

        if (!createPipeline())
        {
            return false;
        }

        gst_element_set_state(
            m_pipeline,
            GST_STATE_PLAYING);

        m_feedThread =
            std::thread(
                &ProviderTestApp::feedAudio,
                this);

        m_loop =
            g_main_loop_new(
                nullptr,
                FALSE);

        g_main_loop_run(
            m_loop);

        if (m_feedThread.joinable()) {
            m_feedThread.join();
        }

        if (m_pipeline)
        {
            gst_element_set_state(
             m_pipeline,
             GST_STATE_NULL);

            gst_object_unref(
            m_pipeline);

            m_pipeline = nullptr;
        }

        if (m_loop)
        {
            g_main_loop_unref(
            m_loop);

            m_loop = nullptr;
        }

        m_appsrc = nullptr;
        m_audioSource.reset();

        return true;
    }

private:

    bool createPipeline()
    {
        m_pipeline =
            gst_pipeline_new(nullptr);

        if (!m_pipeline)
            return false;

        m_appsrc =
            gst_element_factory_make(
                "appsrc",
                nullptr);

        if (!m_appsrc)
            return false;

        g_object_set(
            G_OBJECT(m_appsrc),
            "is-live",
            TRUE,
            "stream-type",
            GST_APP_STREAM_TYPE_STREAM,
            "format",
            GST_FORMAT_TIME,
            nullptr);

        bool result = true;

        if (m_audioFormat.type ==
                rdk::tts::AudioType::PCM)
        {
            std::cout
                << "PCM playback"
                << std::endl;

            GstCaps* caps =
                gst_caps_new_simple(
                    "audio/x-raw",

                    "format",
                    G_TYPE_STRING,
                    m_audioFormat.pcmConfig
                        .format.c_str(),

                    "rate",
                    G_TYPE_INT,
                    m_audioFormat.pcmConfig
                        .rateHz,

                    "channels",
                    G_TYPE_INT,
                    m_audioFormat.pcmConfig
                        .channels,

                    "layout",
                    G_TYPE_STRING,
                    "interleaved",

                    nullptr);

            g_object_set(
                G_OBJECT(m_appsrc),
                "caps",
                caps,
                nullptr);

            gst_caps_unref(caps);

            result =
                systemAudioGeneratePipeline(
                    m_pipeline,
                    m_appsrc,
                    nullptr,
                    &m_audioSink,
                    &m_audioVolume,
                    PCM,
                    APP,
                    DATA,
                    false);
        }
        else
        {
            std::cout
                << "MP3 playback"
                << std::endl;

            result =
                systemAudioGeneratePipeline(
                    m_pipeline,
                    m_appsrc,
                    nullptr,
                    &m_audioSink,
                    &m_audioVolume,
                    MP3,
                    APP,
                    HTTPSRC,
                    false);
        }

        if (!result)
        {
            std::cout
                << "Pipeline generation failed"
                << std::endl;
            return false;
        }

        GstBus* bus =
            gst_element_get_bus(
                m_pipeline);

        gst_bus_add_watch(
            bus,
            busCallback,
            this);

        gst_object_unref(bus);

        return true;
    }

    void feedAudio()
    {
        constexpr size_t BUFFER_SIZE = 8192;

        std::vector<uint8_t> buffer(
            BUFFER_SIZE);

        while (true)
        {
            int bytes =
                m_audioSource->read(
                    buffer.data(),
                    buffer.size());

            if (bytes < 0)
            {
                if (m_audioSource && m_audioSource->lastStatus() ==
                        SynthesisStatus::Cancelled)
                {
                    std::cout
                    << "Speech cancelled"
                    << std::endl;
                }
                else
                {
                    std::cout
                    << "Audio source error"
                    << std::endl;
                }
                gst_app_src_end_of_stream(
                GST_APP_SRC(m_appsrc));

                break;
            }

            if (bytes == 0)
            {
                std::cout
                    << "End of stream"
                    << std::endl;
                gst_app_src_end_of_stream(
                    GST_APP_SRC(m_appsrc));

                break;
            }

            GstBuffer* gstBuffer =
                gst_buffer_new_allocate(
                    nullptr,
                    bytes,
                    nullptr);

            gst_buffer_fill(
                gstBuffer,
                0,
                buffer.data(),
                bytes);

            std::cout
                << "Pushing "
                << bytes
                << " bytes to pipeline"
                << std::endl;
            GstFlowReturn flowReturn =
                GST_FLOW_OK;

            g_signal_emit_by_name(
                m_appsrc,
                "push-buffer",
                gstBuffer,
                &flowReturn);

            gst_buffer_unref(
                gstBuffer);

            if (flowReturn
                    != GST_FLOW_OK)
            {
                break;
            }
        }
    }

    static gboolean busCallback(
            GstBus*,
            GstMessage* msg,
            gpointer userData)
    {
        auto* self =
            static_cast<
                ProviderTestApp*>(
                    userData);

        switch (
            GST_MESSAGE_TYPE(msg))
        {
            case GST_MESSAGE_EOS:

                std::cout
                    << "EOS"
                    << std::endl;

                g_main_loop_quit(
                    self->m_loop);

                break;

            case GST_MESSAGE_ERROR:
            {
                GError* error = nullptr;
                gchar* debug = nullptr;

                gst_message_parse_error(
                    msg,
                    &error,
                    &debug);

                std::cout
                    << "GST ERROR: "
                    << error->message
                    << std::endl;

                g_error_free(error);
                g_free(debug);

                g_main_loop_quit(
                    self->m_loop);

                break;
            }

            default:
                break;
        }

        return TRUE;
    }

    void cleanup()
    {
        if (m_audioSource)
        {
            m_audioSource->cancel();
        }
        if (m_loop)
        {
            g_main_loop_quit(m_loop);
        }
        if (m_speechThread.joinable()) {
            m_speechThread.join();
        }
        if (m_feedThread.joinable()) {
            m_feedThread.join();
        }
        if (m_pipeline)
        {
            gst_element_set_state(
                m_pipeline,
                GST_STATE_NULL);

            gst_object_unref(
                m_pipeline);

            m_pipeline = nullptr;
        }

        if (m_loop)
        {
            g_main_loop_unref(
                m_loop);

            m_loop = nullptr;
        }

        if (m_provider)
        {
            m_provider->close();

            m_destroyProvider(
                m_provider.release());
        }

        if (m_libraryHandle)
        {
            dlclose(
                m_libraryHandle);

            m_libraryHandle = nullptr;
        }

        systemAudioDeinitialize();
    }

private:

    void* m_libraryHandle{nullptr};

    DestroyProviderFn m_destroyProvider{nullptr};

    struct ProviderDeleter
    {
        void operator()(ITTSProvider*) {}
    };

    std::unique_ptr<
        ITTSProvider,
        ProviderDeleter>
        m_provider;

    std::unique_ptr<IAudioSource>
        m_audioSource;

    AudioFormat m_audioFormat;

    std::string m_config;

    GstElement* m_pipeline{nullptr};
    GstElement* m_appsrc{nullptr};

    GstElement* m_audioSink{nullptr};
    GstElement* m_audioVolume{nullptr};

    GMainLoop* m_loop{nullptr};

    std::thread m_feedThread;
    std::thread m_speechThread;
};

int main(
        int argc,
        char* argv[])
{
    if (argc < 3)
    {
        std::cout
            << "Usage:\n"
            << argv[0]
            << " <provider.so>"
            << " <config.json>"
            << std::endl;

        return -1;
    }

    ProviderTestApp app;

    if (!app.initialize(
            argv[1],
            argv[2]))
    {
        return -1;
    }

    while (true)
    {
        std::cout << std::endl;
        std::cout << "version 3.0 ======================" << std::endl;
        std::cout << "1. Speak" << std::endl;
        std::cout << "2. List Voices" << std::endl;
        std::cout << "3. Cancel" << std::endl;
        std::cout << "4. Exit" << std::endl;
        std::cout << "======================" << std::endl;
        std::cout << " Enter choice: ";

        int choice = 0;
        std::cin >> choice;
        std::cin.ignore(
                std::numeric_limits<std::streamsize>::max(),
                '\n');

        switch (choice)
        {
            case 1:
            {
                std::string text;
                std::string language;
                std::cout
                    << "Enter text: ";

                std::getline(
                        std::cin,
                        text);
                std::cout
                    << "Enter language: ";
                std::getline(
                        std::cin,
                        language);

                if (language.empty()) {
                    language = "en-US";
                }

                if (text.empty()) {
                    break;
                }
                double rate = 1.0;

                std::cout
                << "Enter rate (0.1 - 1.0): ";
                std::cin >> rate;
                std::cin.ignore(
                        std::numeric_limits<std::streamsize>::max(),
                        '\n');

                app.startSpeak(text, language, rate);
                break;
            }

            case 2:
            {
                app.listVoices();
                break;
            }

            case 3:
            {
                app.cancelSpeech();
                break;
            }

            case 4:
            {
                return 0;
            }

            default:
            {
                std::cout
                    << "Invalid choice"
                    << std::endl;
                break;
            }
        }
    }

    return 0;
}

              
