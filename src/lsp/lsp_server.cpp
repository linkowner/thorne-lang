#include "lsp/lsp_server.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include <llvm/Support/JSON.h>
#include <llvm/Support/raw_ostream.h>

#include "diagnostics.hpp"
#include "driver.hpp"

namespace fs = std::filesystem;
namespace json = llvm::json;

using std::string;
using std::vector;
using std::unordered_map;

namespace lang::lsp {
namespace {

string uri_to_path(llvm::StringRef uri) {
    if(uri.starts_with("file:///")) {
        string raw = uri.substr(8).str();
        // Decode %3A = ':' and %20 = ' '
        string out;
        for(std::size_t i = 0; i < raw.size(); ++i) {
            if(raw[i] == '%' && i + 2 < raw.size()) {
                int hex = std::strtol(raw.substr(i + 1, 2).c_str(), nullptr, 16);
                out.push_back(static_cast<char>(hex));
                i += 2;
            } else {
                out.push_back(raw[i]);
            }
        }
        return out;
    }
    return uri.str();
}

void send_message(const string& body) {
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body;
    std::cout.flush();
}

void publish_diagnostics(const string& uri, const string& text) {
    DiagnosticEngine diag;
    diag.set_max_errors(25);

    Driver driver(diag);
    fs::path file_path = uri_to_path(uri);
    driver.check_buffer(file_path, text);

    string out_str;
    llvm::raw_string_ostream os(out_str);
    json::OStream j(os);

    j.object([&] {
        j.attribute("jsonrpc", "2.0");
        j.attribute("method", "textDocument/publishDiagnostics");
        j.attributeObject("params", [&] {
            j.attribute("uri", uri);
            j.attributeArray("diagnostics", [&] {
                for(const auto& d : diag.get_diagnostics()) {
                    int line = d.location.line > 0 ? static_cast<int>(d.location.line) - 1 : 0;
                    int col  = d.location.column > 0 ? static_cast<int>(d.location.column) - 1 : 0;
                    int sev  = (d.severity == Severity::Warning) ? 2 : 1;

                    j.object([&] {
                        j.attributeObject("range", [&] {
                            j.attributeObject("start", [&] {
                                j.attribute("line", line);
                                j.attribute("character", col);
                            });
                            j.attributeObject("end", [&] {
                                j.attribute("line", line);
                                j.attribute("character", col + 12);
                            });
                        });
                        j.attribute("severity", sev);
                        j.attribute("source", "thorne");
                        j.attribute("message", d.message);
                    });
                }
            });
        });
    });

    os.flush();
    send_message(out_str);
}

} // namespace

int run_server() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    unordered_map<string, string> open_docs;

    while(true) {
        string line;
        std::size_t content_length = 0;

        while(std::getline(std::cin, line)) {
            if(!line.empty() && line.back() == '\r') line.pop_back();
            if(line.empty()) break;
            if(line.rfind("Content-Length:", 0) == 0) {
                content_length = static_cast<std::size_t>(std::stoull(line.substr(15)));
            }
        }

        if(!std::cin || content_length == 0) break;

        string payload(content_length, '\0');
        std::cin.read(payload.data(), static_cast<std::streamsize>(content_length));
        if(!std::cin) break;

        auto parsed = json::parse(payload);
        if(!parsed) continue;
        auto* obj = parsed->getAsObject();
        if(!obj) continue;

        auto method = obj->getString("method");
        auto* id_val = obj->get("id");

        if(method && *method == "initialize" && id_val) {
            string resp;
            llvm::raw_string_ostream os(resp);
            json::OStream j(os);
            j.object([&] {
                j.attribute("jsonrpc", "2.0");
                j.attribute("id", *id_val);
                j.attributeObject("result", [&] {
                    j.attributeObject("capabilities", [&] {
                        j.attribute("textDocumentSync", 1); // Full document sync
                        j.attributeObject("completionProvider", [&] {
                            j.attributeArray("triggerCharacters", [&] {
                                j.value(".");
                                j.value(":");
                            });
                        });
                    });
                });
            });
            os.flush();
            send_message(resp);
        } else if(method && *method == "shutdown" && id_val) {
            string resp;
            llvm::raw_string_ostream os(resp);
            json::OStream j(os);
            j.object([&] {
                j.attribute("jsonrpc", "2.0");
                j.attribute("id", *id_val);
                j.attribute("result", nullptr);
            });
            os.flush();
            send_message(resp);
        } else if(method && *method == "exit") {
            break;
        } else if(method && *method == "textDocument/didOpen") {
            if(auto* params = obj->getObject("params")) {
                if(auto* td = params->getObject("textDocument")) {
                    auto uri = td->getString("uri");
                    auto text = td->getString("text");
                    if(uri && text) {
                        open_docs[uri->str()] = text->str();
                        publish_diagnostics(uri->str(), text->str());
                    }
                }
            }
        } else if(method && *method == "textDocument/didChange") {
            if(auto* params = obj->getObject("params")) {
                if(auto* td = params->getObject("textDocument")) {
                    auto uri = td->getString("uri");
                    auto* changes = params->getArray("contentChanges");
                    if(uri && changes && !changes->empty()) {
                        if(auto* ch0 = (*changes)[0].getAsObject()) {
                            if(auto text = ch0->getString("text")) {
                                open_docs[uri->str()] = text->str();
                                publish_diagnostics(uri->str(), text->str());
                            }
                        }
                    }
                }
            }
        } else if(method && *method == "textDocument/completion" && id_val) {
            string uri;
            int line = 0;
            int character = 0;
            if(auto* params = obj->getObject("params")) {
                if(auto* td = params->getObject("textDocument")) {
                    if(auto u = td->getString("uri")) uri = u->str();
                }
                if(auto* pos = params->getObject("position")) {
                    if(auto l = pos->getInteger("line")) line = static_cast<int>(*l);
                    if(auto c = pos->getInteger("character")) character = static_cast<int>(*c);
                }
            }

            vector<Driver::CompletionSymbol> syms;
            if(!uri.empty() && open_docs.contains(uri)) {
                DiagnosticEngine quiet;
                Driver driver(quiet);
                syms = driver.get_completions(uri_to_path(uri), open_docs[uri], line, character);
            }

            string resp;
            llvm::raw_string_ostream os(resp);
            json::OStream j(os);
            j.object([&] {
                j.attribute("jsonrpc", "2.0");
                j.attribute("id", *id_val);
                j.attributeArray("result", [&] {
                    for(const auto& s : syms) {
                        j.object([&] {
                            j.attribute("label", s.label);
                            j.attribute("kind", s.kind);
                            j.attribute("detail", s.detail);
                            j.attribute("insertText", s.insert_text);
                        });
                    }
                    const char* kws[] = {
                        "load", "use", "namespace", "struct", "enum", "extend",
                        "func", "let", "const", "return", "if", "else", "while",
                        "for", "in", "loop", "break", "continue", "switch", "case", "default",
                        "int", "float", "bool", "char", "str", "void"
                    };
                    for(const char* kw : kws) {
                        j.object([&] {
                            j.attribute("label", kw);
                            j.attribute("kind", 14); // Keyword
                        });
                    }
                });
            });
            os.flush();
            send_message(resp);
        }
    }

    return 0;
}

}