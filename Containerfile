FROM ghcr.io/tcarland/tcanetpp:v1.7.3

ENV TCAMAKE_PROJECT=/opt
ENV TCAMAKE_HOME=/opt/tcamake
ENV TCAMAKE_PREFIX=/usr

USER root

COPY . /opt/tcajson

RUN chown -R tdh /opt/tcajson && \
    cd tcajson && \
    make arlib && \
    make install

WORKDIR /opt/tcajson
USER tdh
