// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

std::string readFile(const char* path) {
    std::ifstream stream(path);
    std::ostringstream contents;
    contents << stream.rdbuf();
    return contents.str();
}

std::string functionBody(const std::string& source,
                         const std::string& function,
                         const std::string& nextFunction) {
    const size_t start = source.find(function);
    assert(start != std::string::npos);
    const size_t end = source.find(nextFunction, start + function.size());
    assert(end != std::string::npos);
    return source.substr(start, end - start);
}

} // namespace

int main(int argc, char* argv[]) {
    assert(argc == 2);
    const std::string source = readFile(argv[1]);
    assert(!source.empty());

    assert(source.find("std::shared_ptr<BulkInSession> input") != std::string::npos);
    assert(source.find("ioDataWithCapacity:capacity") != std::string::npos);
    assert(source.find("__strong NSMutableData* buffers[depth]") != std::string::npos);
    assert(source.find("__strong NSMutableData* buffers[USBWriteQueue::depth]") != std::string::npos);
    assert(source.find("bulkOutPacket") == std::string::npos);

    const auto submit = functionBody(source, "RNDISUSBTransport::submitRead",
                                     "RNDISUSBTransport::readEthernetFrame");
    assert(submit.find("enqueueIORequestWithData:input->buffers[slot]") != std::string::npos);
    assert(submit.find("input->queue.complete") != std::string::npos);
    assert(submit.find("impl_.get()") == std::string::npos);
    const std::string readBody = functionBody(source,
                                               "RNDISUSBTransport::readEthernetFrame",
                                               "RNDISUSBTransport::writeEthernetFrame");
    assert(readBody.find("@autoreleasepool") != std::string::npos);
    assert(readBody.find("input.queue.wait") != std::string::npos);
    assert(readBody.find("transferred > buffer.length") != std::string::npos);
    assert(readBody.find("sendIORequestWithData:") == std::string::npos);
    assert(readBody.find("rndis::ethernetFrameViews") != std::string::npos);
    assert(readBody.find("NSMutableData alloc") == std::string::npos);

    const std::string writeBody = functionBody(source,
                                                "RNDISUSBTransport::writeEthernetFrame",
                                                "RNDISUSBTransport::close");
    assert(writeBody.find("@autoreleasepool") != std::string::npos);
    assert(writeBody.find("output->buffers[slot]") != std::string::npos);
    assert(writeBody.find("buffer.mutableBytes") != std::string::npos);
    assert(writeBody.find("rndis::wrapTransfer") != std::string::npos);
    assert(writeBody.find("reserve(layout.ethernetBytes, length") != std::string::npos);
    assert(writeBody.find("enqueueIORequestWithData:") != std::string::npos);
    assert(writeBody.find("output->queue.reserve") != std::string::npos);
    assert(writeBody.find("output->queue.complete") != std::string::npos);
    assert(writeBody.find("impl_.get()") == std::string::npos);
    assert(writeBody.find("sendIORequestWithData:") == std::string::npos);
    assert(writeBody.find("dataWithBytes:") == std::string::npos);

    std::cout << "USB transport memory contract passed\n";
    return 0;
}
